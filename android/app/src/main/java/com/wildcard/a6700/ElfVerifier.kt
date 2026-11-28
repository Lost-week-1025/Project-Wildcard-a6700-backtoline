package com.wildcard.a6700

import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.security.MessageDigest

data class VerifiedPayload(
    val name: String,
    val bytes: ByteArray,
    val sha256: String,
    val dtInit: Long,
)

object ElfVerifier {
    const val MAX_BLOB_SIZE = 65536
    private const val EI_CLASS_64 = 2
    private const val EI_DATA_LE = 1
    private const val ET_DYN = 3
    private const val EM_AARCH64 = 183
    private const val PT_DYNAMIC = 2
    private const val DT_NULL = 0L
    private const val DT_NEEDED = 1L
    private const val DT_INIT = 12L

    private val FORBIDDEN_FLASH_PATHS = listOf(
        "/dev/nflash".toByteArray(Charsets.US_ASCII),
        "/cp/cpapp".toByteArray(Charsets.US_ASCII),
        "/setting/BACKUP".toByteArray(Charsets.US_ASCII),
    )

    fun sha256Hex(data: ByteArray): String {
        val dig = MessageDigest.getInstance("SHA-256").digest(data)
        return dig.joinToString("") { "%02x".format(it) }
    }

    fun parseManifestSha256(manifestText: String): Map<String, String> {
        val result = LinkedHashMap<String, String>()
        val re = Regex("\"file\"\\s*:\\s*\"([^\"]+)\"[^}]*?\"sha256\"\\s*:\\s*\"([0-9a-fA-F]{64})\"")
        for (m in re.findAll(manifestText)) {
            result[m.groupValues[1]] = m.groupValues[2].lowercase()
        }
        return result
    }

    fun verify(name: String, data: ByteArray, expectedSha256: String? = null): VerifiedPayload {
        if (data.isEmpty() || data.size >= MAX_BLOB_SIZE) {
            throw IllegalArgumentException("$name: size ${data.size} out of range (1..${MAX_BLOB_SIZE - 1})")
        }
        if (data.size < 64 ||
            data[0] != 0x7F.toByte() ||
            data[1] != 'E'.code.toByte() ||
            data[2] != 'L'.code.toByte() ||
            data[3] != 'F'.code.toByte()
        ) {
            throw IllegalArgumentException("$name: not an ELF file")
        }
        val eiClass = data[4].toInt() and 0xFF
        val eiData = data[5].toInt() and 0xFF
        if (eiClass != EI_CLASS_64 || eiData != EI_DATA_LE) {
            throw IllegalArgumentException("$name: expected ELF64 LE (got class=$eiClass data=$eiData)")
        }

        val bb = ByteBuffer.wrap(data).order(ByteOrder.LITTLE_ENDIAN)
        val eType = bb.getShort(16).toInt() and 0xFFFF
        val eMachine = bb.getShort(18).toInt() and 0xFFFF
        if (eType != ET_DYN || eMachine != EM_AARCH64) {
            throw IllegalArgumentException("$name: expected ET_DYN/EM_AARCH64 (got type=$eType mach=$eMachine)")
        }

        val ePhoff = bb.getLong(32).toInt()
        val ePhentsize = bb.getShort(54).toInt() and 0xFFFF
        val ePhnum = bb.getShort(56).toInt() and 0xFFFF

        var dynOff = -1
        var dynSize = 0
        for (i in 0 until ePhnum) {
            val ph = ePhoff + i * ePhentsize
            if (ph + 56 > data.size) {
                throw IllegalArgumentException("$name: truncated program header $i")
            }
            val pType = bb.getInt(ph)
            if (pType == PT_DYNAMIC) {
                dynOff = bb.getLong(ph + 8).toInt()
                dynSize = bb.getLong(ph + 32).toInt()
                break
            }
        }
        if (dynOff < 0 || dynOff + dynSize > data.size) {
            throw IllegalArgumentException("$name: missing or invalid PT_DYNAMIC")
        }

        var dtInit = 0L
        var dtNeeded = 0
        var off = dynOff
        while (off + 16 <= dynOff + dynSize) {
            val tag = bb.getLong(off)
            val value = bb.getLong(off + 8)
            if (tag == DT_NULL) break
            if (tag == DT_INIT) dtInit = value
            else if (tag == DT_NEEDED) dtNeeded++
            off += 16
        }

        if (dtInit == 0L) {
            throw IllegalArgumentException("$name: missing DT_INIT (_init entry point)")
        }
        if (dtNeeded != 0) {
            throw IllegalArgumentException("$name: has $dtNeeded DT_NEEDED deps (must be 0)")
        }

        for (bad in FORBIDDEN_FLASH_PATHS) {
            if (containsBytes(data, bad)) {
                throw IllegalArgumentException("$name: forbidden flash path '${String(bad, Charsets.US_ASCII)}' found!")
            }
        }

        val actualSha = sha256Hex(data)
        if (expectedSha256 != null && !actualSha.equals(expectedSha256, ignoreCase = true)) {
            throw IllegalArgumentException(
                "$name: SHA-256 mismatch (got ${actualSha.take(16)}..., expected ${expectedSha256.take(16)}...)"
            )
        }

        return VerifiedPayload(name = name, bytes = data, sha256 = actualSha, dtInit = dtInit)
    }

    private fun containsBytes(haystack: ByteArray, needle: ByteArray): Boolean {
        if (needle.isEmpty() || haystack.size < needle.size) return false
        outer@ for (i in 0..(haystack.size - needle.size)) {
            for (j in needle.indices) {
                if (haystack[i + j] != needle[j]) continue@outer
            }
            return true
        }
        return false
    }
}
