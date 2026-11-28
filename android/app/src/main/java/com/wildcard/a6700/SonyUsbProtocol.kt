package com.wildcard.a6700

import android.hardware.usb.UsbConstants
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbDeviceConnection
import android.hardware.usb.UsbEndpoint
import android.hardware.usb.UsbInterface
import android.hardware.usb.UsbManager
import kotlinx.coroutines.delay
import java.io.ByteArrayOutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * Pure Kotlin Android USB-OTG implementation of Sony PMCA-RE (MSC 054C:0E76 -> Service 054C:0336)
 * and FireHydrant Jiritsu file transport (commands 15/16/17/18 on /tmp/jiritsu/).
 *
 * 100% Zero-Flash RAM-Only guarantees:
 *   - Only allowed scratch names: stage.so, libJit.so, rampatch.result inside /tmp/jiritsu/
 *   - Strict pre-flight emptiness check before writing anything
 *   - Full SHA-256 readback verification of stage.so before triggering libJit.so
 *   - Mandatory same-session cleanup of all scratch files + StopSenser in finally{}
 */
class SonyUsbSession(
    private val usbManager: UsbManager,
    private val requestPermission: suspend (UsbDevice) -> Boolean,
    private val log: (String) -> Unit,
) {
    companion object {
        const val SONY_VID = 0x054C
        const val MSC_PID = 0x0E76
        const val SVC_PID = 0x0336

        const val STAGE_NAME = "stage.so"
        const val TRIGGER_NAME = "libJit.so"
        const val RESULT_NAME = "rampatch.result"
        private val ALLOWED_NAMES = setOf(STAGE_NAME, TRIGGER_NAME, RESULT_NAME)
        private const val JIRITSU_PREFIX = "/tmp/jiritsu/"
        private const val MAX_TEMP_SIZE = 65536

        private const val CTRL_REQ_TYPE_VENDOR_OTHER_OUT = 0x43
        private const val SENSER_PFUNC_ADJUST = 0x40
        private const val SENSER_HDR_SIZE = 12
        private const val SENSER_PART_MAX = 0x100000
        private const val SENSER_PKT_ALIGN = 1024
        private const val BULK_CHUNK_MAX = 0x4000 // 16 KiB: safe across all Android USB kernels (API 26+)

        fun packSenserHeader(size: Int, pFunc: Int, sequence: Int): ByteArray {
            val bb = ByteBuffer.allocate(SENSER_HDR_SIZE).order(ByteOrder.LITTLE_ENDIAN)
            bb.putInt(size)
            bb.putShort(pFunc.toShort())
            bb.putShort(sequence.toShort())
            bb.put(0)
            bb.put(0)
            bb.put(0)
            bb.put(0)
            return bb.array()
        }

        data class SenserHeader(val size: Int, val pFunc: Int, val sequence: Int, val response: Int)

        fun unpackSenserHeader(buf: ByteArray, offset: Int = 0): SenserHeader {
            require(buf.size - offset >= SENSER_HDR_SIZE) { "Senser header too short: ${buf.size - offset}" }
            val bb = ByteBuffer.wrap(buf, offset, SENSER_HDR_SIZE).order(ByteOrder.LITTLE_ENDIAN)
            val size = bb.int
            val pFunc = bb.short.toInt() and 0xFFFF
            val seq = bb.short.toInt() and 0xFFFF
            bb.get() // version
            bb.get() // miconType
            bb.get() // offsetType
            val response = bb.get().toInt() and 0xFF
            return SenserHeader(size, pFunc, seq, response)
        }

        fun packMscCbw(direction: Int, command: ByteArray, dataSize: Int, tag: Int = 0): ByteArray {
            val bb = ByteBuffer.allocate(31).order(ByteOrder.LITTLE_ENDIAN)
            bb.put('U'.code.toByte())
            bb.put('S'.code.toByte())
            bb.put('B'.code.toByte())
            bb.put('C'.code.toByte())
            bb.putInt(tag)
            bb.putInt(dataSize)
            bb.put(direction.toByte())
            bb.put(0) // lun
            bb.put(command.size.toByte())
            val cmdPadded = ByteArray(16)
            command.copyInto(cmdPadded, 0, 0, minOf(command.size, 16))
            bb.put(cmdPadded)
            return bb.array()
        }

        fun packJiritsuCommand(cmd: Int, body: ByteArray): ByteArray {
            val out = ByteArray(4 + body.size)
            out[0] = 0x01
            out[1] = 0x10 // 0x1001 LE
            out[2] = (cmd and 0xFF).toByte()
            out[3] = ((cmd ushr 8) and 0xFF).toByte()
            body.copyInto(out, 4)
            return out
        }
    }

    private class BulkTransport(
        val device: UsbDevice,
        val conn: UsbDeviceConnection,
        val intf: UsbInterface,
        val epIn: UsbEndpoint,
        val epOut: UsbEndpoint,
    ) : AutoCloseable {
        fun vendorRequestOut(request: Int, value: Int, index: Int): Int {
            return conn.controlTransfer(CTRL_REQ_TYPE_VENDOR_OTHER_OUT, request, value, index, null, 0, 5000)
        }

        fun startSenser() {
            vendorRequestOut(1, 0x37FF, 0xD7AA)
        }

        fun stopSenser() {
            vendorRequestOut(1, 0xC800, 0x2855)
        }

        fun clearHalt(ep: UsbEndpoint) {
            conn.controlTransfer(0x02, 1, 0, ep.address, null, 0, 2000)
        }

        fun writeAll(data: ByteArray, timeoutMs: Int = 15000) {
            var offset = 0
            while (offset < data.size) {
                val chunk = minOf(data.size - offset, BULK_CHUNK_MAX)
                val n = conn.bulkTransfer(epOut, data, offset, chunk, timeoutMs)
                if (n <= 0) {
                    throw RuntimeException("USB bulk OUT failed at $offset/${data.size} (rc=$n)")
                }
                offset += n
            }
        }

        fun readChunk(maxLen: Int, timeoutMs: Int = 15000): ByteArray {
            val buf = ByteArray(maxLen)
            val n = conn.bulkTransfer(epIn, buf, maxLen, timeoutMs)
            if (n < 0) {
                throw RuntimeException("USB bulk IN failed (len=$maxLen, rc=$n)")
            }
            return if (n == 0) ByteArray(0) else buf.copyOf(n)
        }

        fun readExact(length: Int, timeoutMs: Int = 15000): ByteArray {
            val out = ByteArray(length)
            var got = 0
            var emptyCount = 0
            while (got < length) {
                val want = minOf(length - got, BULK_CHUNK_MAX)
                val n = conn.bulkTransfer(epIn, out, got, want, timeoutMs)
                if (n < 0) {
                    throw RuntimeException("USB bulk IN exact failed at $got/$length (rc=$n)")
                }
                if (n == 0) {
                    emptyCount++
                    if (emptyCount > 4) {
                        throw RuntimeException("USB bulk IN stalled at $got/$length bytes")
                    }
                    continue
                }
                emptyCount = 0
                got += n
            }
            return out
        }

        override fun close() {
            try {
                conn.releaseInterface(intf)
            } catch (_: Exception) {
            }
            try {
                conn.close()
            } catch (_: Exception) {
            }
        }
    }

    private var svcTransport: BulkTransport? = null
    private var sequence: Int = 1
    private var healthy: Boolean = true

    private fun openDevice(device: UsbDevice, preferClass: Int? = null): BulkTransport {
        var chosenIntf: UsbInterface? = null
        var chosenIn: UsbEndpoint? = null
        var chosenOut: UsbEndpoint? = null

        for (pass in 0..1) {
            for (i in 0 until device.interfaceCount) {
                val intf = device.getInterface(i)
                if (pass == 0 && preferClass != null && intf.interfaceClass != preferClass) continue
                var epIn: UsbEndpoint? = null
                var epOut: UsbEndpoint? = null
                for (e in 0 until intf.endpointCount) {
                    val ep = intf.getEndpoint(e)
                    if (ep.type == UsbConstants.USB_ENDPOINT_XFER_BULK) {
                        if (ep.direction == UsbConstants.USB_DIR_IN && epIn == null) epIn = ep
                        if (ep.direction == UsbConstants.USB_DIR_OUT && epOut == null) epOut = ep
                    }
                }
                if (epIn != null && epOut != null) {
                    chosenIntf = intf
                    chosenIn = epIn
                    chosenOut = epOut
                    break
                }
            }
            if (chosenIntf != null) break
        }

        val intf = chosenIntf ?: throw RuntimeException(
            "No Bulk IN/OUT interface found on 054C:${"%04X".format(device.productId)}"
        )
        val conn = usbManager.openDevice(device)
            ?: throw RuntimeException("Failed to open Android USB connection for 054C:${"%04X".format(device.productId)}")
        if (!conn.claimInterface(intf, true)) {
            conn.close()
            throw RuntimeException(
                "Could not claim USB interface on 054C:${"%04X".format(device.productId)}. " +
                    "Close any file manager / gallery app accessing the camera and retry."
            )
        }
        return BulkTransport(device, conn, intf, chosenIn!!, chosenOut!!)
    }

    private fun mscReadCswAndClearSense(t: BulkTransport, allowSense: Boolean = true) {
        val csw = t.readExact(13, timeoutMs = 8000)
        if (csw[0] != 'U'.code.toByte() || csw[1] != 'S'.code.toByte() ||
            csw[2] != 'B'.code.toByte() || csw[3] != 'S'.code.toByte()
        ) {
            throw RuntimeException("Wrong MSC status signature")
        }
        val status = csw[12].toInt() and 0xFF
        if (status != 0 && allowSense) {
            // SCSI REQUEST SENSE (0x03, 18 bytes) to clear unit attention
            val senseCmd = byteArrayOf(0x03, 0, 0, 0, 18, 0)
            t.writeAll(packMscCbw(0x80, senseCmd, 18), timeoutMs = 8000)
            try {
                t.readExact(18, timeoutMs = 8000)
            } catch (_: Exception) {
                t.clearHalt(t.epIn)
            }
            mscReadCswAndClearSense(t, allowSense = false)
        }
    }

    private fun mscProbeSony(t: BulkTransport) {
        // 1. SCSI TEST UNIT READY (6 zero bytes)
        t.writeAll(packMscCbw(0x00, ByteArray(6), 0), timeoutMs = 8000)
        mscReadCswAndClearSense(t)

        // 2. SCSI INQUIRY (36 bytes)
        val inqCmd = byteArrayOf(0x12, 0, 0, 0, 36, 0)
        t.writeAll(packMscCbw(0x80, inqCmd, 36), timeoutMs = 8000)
        val data = try {
            t.readExact(36, timeoutMs = 8000)
        } catch (e: Exception) {
            t.clearHalt(t.epIn)
            throw e
        }
        mscReadCswAndClearSense(t)

        val vendor = String(data, 8, 8, Charsets.ISO_8859_1).trim('\u0000', ' ')
        val model = String(data, 16, 16, Charsets.ISO_8859_1).trim('\u0000', ' ')
        log("[USB] MSC Inquiry: vendor='$vendor' model='$model'")
        if (!vendor.contains("Sony", ignoreCase = true)) {
            throw RuntimeException("USB device is not a Sony camera (vendor='$vendor')")
        }
    }

    private fun sendAuthPacket(t: BulkTransport, cmd: Int, data: ByteArray = ByteArray(0)): Pair<Int, ByteArray> {
        t.writeAll(SonySenserCrypto.packAuthPacket(cmd, data), timeoutMs = 10000)
        val raw = t.readExact(SonySenserCrypto.AUTH_PACKET_SIZE, timeoutMs = 10000)
        return SonySenserCrypto.unpackAuthPacket(raw)
    }

    private fun authenticate(t: BulkTransport, isService: Boolean) {
        for (i in 0 until 3) {
            val (ret, challenge) = sendAuthPacket(t, 1)
            if (ret != 2 && ret != 8) {
                throw RuntimeException("Invalid Senser auth challenge response: $ret")
            }
            val msg = if (isService) {
                val key = if (ret == 2) SonySenserCrypto.senserKeysSha1[i] else SonySenserCrypto.senserKeysSha256[i]
                challenge + key
            } else {
                challenge.copyOfRange(0, 4)
            }
            val hash = if (ret == 2) SonySenserCrypto.sha1Faulty(msg) else SonySenserCrypto.sha256(msg)
            val reply = ByteArray(1 + hash.size)
            reply[0] = 1
            hash.copyInto(reply, 1)

            val (ret2, _) = sendAuthPacket(t, 3, reply)
            if (ret2 != 4) {
                throw RuntimeException("Invalid Senser auth verify response: $ret2")
            }
        }
        val (retFinal, finalData) = sendAuthPacket(t, 5)
        if (retFinal != 6) {
            throw RuntimeException("Invalid Senser auth final response: $retFinal")
        }
        val res = finalData[0].toInt() and 0xFF
        if (res != 1) {
            throw RuntimeException("Senser auth rejected with code $res")
        }
    }

    suspend fun connect(waitSeconds: Int = 45) {
        val sonyDevices = usbManager.deviceList.values.filter { it.vendorId == SONY_VID }
        log("[USB] Visible Sony devices: ${sonyDevices.size}")
        for (d in sonyDevices) {
            log("      054C:${"%04X".format(d.productId)} (${d.productName ?: "Sony Camera"})")
        }

        var svcDev = sonyDevices.firstOrNull { it.productId == SVC_PID }
        if (svcDev == null) {
            val mscDev = sonyDevices.firstOrNull { it.productId == MSC_PID }
                ?: sonyDevices.firstOrNull()
                ?: throw RuntimeException(
                    "No Sony camera detected over USB-OTG.\n" +
                        "Check: (1) USB Power Supply = OFF, (2) USB Connection Mode = Mass Storage (MSC), " +
                        "(3) OTG cable firmly connected."
                )

            if (!usbManager.hasPermission(mscDev)) {
                log("[USB] Requesting Android USB permission for Sony MSC (054C:${"%04X".format(mscDev.productId)})...")
                if (!requestPermission(mscDev)) {
                    throw RuntimeException("Android USB permission denied for Sony MSC camera.")
                }
            }

            openDevice(mscDev, preferClass = UsbConstants.USB_CLASS_MASS_STORAGE).use { msc ->
                mscProbeSony(msc)
                log("[USB] Asking camera to switch to Sony Service Mode (054C:0336)...")
                try {
                    msc.startSenser()
                } catch (e: Exception) {
                    log("[USB] StartSenser note: ${e.message}")
                }
                try {
                    authenticate(msc, isService = false)
                    log("[USB] Round 1 authentication passed.")
                } catch (e: Exception) {
                    log("[USB] Round 1 ended early (${e.message}); polling for 054C:0336...")
                }
                try {
                    msc.stopSenser()
                } catch (_: Exception) {
                }
            }

            log("[USB] Waiting up to ${waitSeconds}s for Sony Service Mode (054C:0336)...")
            log("      First run? Tap ALLOW on the Android USB popup (check 'Always')!")
            val deadline = System.currentTimeMillis() + waitSeconds * 1000L
            while (System.currentTimeMillis() < deadline) {
                delay(500)
                val found = usbManager.deviceList.values.firstOrNull {
                    it.vendorId == SONY_VID && it.productId == SVC_PID
                }
                if (found != null) {
                    svcDev = found
                    break
                }
            }
            if (svcDev == null) {
                throw RuntimeException(
                    "Sony Service Mode (054C:0336) did not appear within ${waitSeconds}s. " +
                        "Make sure USB Power Supply is OFF in camera menu and try again."
                )
            }
        } else {
            log("[USB] Sony Service Mode (054C:0336) already active.")
        }

        val targetSvc = svcDev!!
        if (!usbManager.hasPermission(targetSvc)) {
            log("[USB] Requesting Android USB permission for Sony Service Mode (054C:0336)...")
            if (!requestPermission(targetSvc)) {
                throw RuntimeException("Android USB permission denied for Sony Service Mode (054C:0336).")
            }
        }

        // Brief settle delay after permission grant before Round 2 auth
        delay(250)
        var lastErr: Exception? = null
        for (attempt in 1..3) {
            var opened: BulkTransport? = null
            try {
                opened = openDevice(targetSvc, preferClass = UsbConstants.USB_CLASS_VENDOR_SPEC)
                try {
                    opened.startSenser()
                } catch (_: Exception) {
                }
                authenticate(opened, isService = true)
                svcTransport = opened
                sequence = 1
                healthy = true
                log("[USB] Round 2 authentication passed! Jiritsu channel ready.")
                return
            } catch (e: Exception) {
                opened?.close()
                lastErr = e
                log("[USB] Round 2 attempt $attempt failed (${e.message}), retrying...")
                delay(600)
            }
        }
        throw RuntimeException("Round 2 authentication failed on 054C:0336: ${lastErr?.message}", lastErr)
    }

    private fun sendSenserPacket(pFunc: Int, data: ByteArray): Pair<Int, ByteArray> {
        if (!healthy) throw RuntimeException("Session state unknown; aborting further commands")
        val t = svcTransport ?: throw RuntimeException("Not connected to Sony Service Mode")

        try {
            var offset = 0
            while (offset < data.size) {
                val rem = data.size - offset
                val sliceLen = minOf(rem, SENSER_PART_MAX)
                val hdr = packSenserHeader(rem, pFunc, sequence)
                val packet = ByteArray(hdr.size + sliceLen)
                hdr.copyInto(packet, 0)
                data.copyInto(packet, hdr.size, offset, offset + sliceLen)
                t.writeAll(packet, timeoutMs = 20000)
                offset += sliceLen
            }

            val out = ByteArrayOutputStream()
            var total: Int? = null
            var responseCode = 0
            val hdrReadLen = maxOf(t.epIn.maxPacketSize, 64)

            while (true) {
                var raw = ByteArray(0)
                for (r in 0 until 4) {
                    raw = t.readChunk(hdrReadLen, timeoutMs = 20000)
                    if (raw.isNotEmpty()) break
                }
                if (raw.size < SENSER_HDR_SIZE) {
                    throw RuntimeException("Service answer header is ${raw.size} bytes, expected >= $SENSER_HDR_SIZE")
                }
                val hdr = unpackSenserHeader(raw, 0)
                if (hdr.sequence != sequence) {
                    throw RuntimeException("Wrong Senser sequence ${hdr.sequence} (expected $sequence)")
                }
                responseCode = hdr.response
                if (total == null) {
                    total = hdr.size
                }
                val part = minOf(total - out.size(), SENSER_PART_MAX)
                var got = 0
                if (raw.size > SENSER_HDR_SIZE) {
                    val extra = raw.size - SENSER_HDR_SIZE
                    if (extra > part) {
                        throw RuntimeException("Service answer header overran part by ${extra - part} bytes")
                    }
                    out.write(raw, SENSER_HDR_SIZE, extra)
                    got += extra
                }
                var empty = 0
                while (got < part) {
                    val want = minOf(part - got, BULK_CHUNK_MAX)
                    val ask = ((want + SENSER_PKT_ALIGN - 1) / SENSER_PKT_ALIGN) * SENSER_PKT_ALIGN
                    val chunk = t.readChunk(ask, timeoutMs = 20000)
                    if (chunk.isEmpty()) {
                        empty++
                        if (empty > 4) {
                            throw RuntimeException("Service answer stalled at ${out.size()}/$total bytes")
                        }
                        continue
                    }
                    if (chunk.size > want) {
                        throw RuntimeException("Service answer overran part by ${chunk.size - want} bytes")
                    }
                    empty = 0
                    out.write(chunk)
                    got += chunk.size
                }
                if (out.size() >= total) break
            }
            sequence++
            return responseCode to out.toByteArray()
        } catch (e: Exception) {
            healthy = false
            throw e
        }
    }

    private fun jiritsuCmd(cmd: Int, body: ByteArray, allowMissing: Boolean = false): ByteArray? {
        require(cmd in setOf(15, 16, 17, 18)) { "Disallowed Jiritsu command $cmd" }
        val (resp, out) = sendSenserPacket(SENSER_PFUNC_ADJUST, packJiritsuCommand(cmd, body))
        if (resp != 0 || out.size < 4) {
            throw RuntimeException("Malformed Jiritsu response code=$resp len=${out.size}")
        }
        val status = ByteBuffer.wrap(out, 0, 4).order(ByteOrder.LITTLE_ENDIAN).int
        if (allowMissing && status == 0x10000006) {
            return null
        }
        if (status != 0) {
            throw RuntimeException("Jiritsu status 0x${status.toUInt().toString(16)}")
        }
        return out.copyOfRange(4, out.size)
    }

    private fun select(name: String) {
        require(name in ALLOWED_NAMES) { "Filename not allowed: $name" }
        val pathBytes = (JIRITSU_PREFIX + name).toByteArray(Charsets.US_ASCII)
        val body = ByteArray(1 + pathBytes.size + 1)
        body[0] = 0
        pathBytes.copyInto(body, 1)
        body[body.size - 1] = 0
        jiritsuCmd(15, body)
    }

    fun readFile(name: String, missingOk: Boolean = false): ByteArray? {
        select(name)
        return jiritsuCmd(17, byteArrayOf(0, 0xFF.toByte(), 0), allowMissing = missingOk)
    }

    fun writeFile(name: String, data: ByteArray) {
        require(data.isNotEmpty() && data.size <= MAX_TEMP_SIZE) { "Invalid write size ${data.size}" }
        select(name)
        val body = ByteArray(3 + data.size)
        body[0] = 0
        body[1] = 0xFF.toByte()
        body[2] = 0
        data.copyInto(body, 3)
        jiritsuCmd(16, body)
    }

    fun removeFile(name: String) {
        select(name)
        jiritsuCmd(18, byteArrayOf(0, 0xFF.toByte()))
    }

    fun checkEmptyPreflight() {
        val stale = listOf(STAGE_NAME, TRIGGER_NAME, RESULT_NAME).filter { readFile(it, missingOk = true) != null }
        if (stale.isNotEmpty()) {
            throw RuntimeException(
                "Leftover files in /tmp/jiritsu/: $stale. Tap 'Clean /tmp/jiritsu' first."
            )
        }
    }

    fun cleanupScratch() {
        for (fn in listOf(TRIGGER_NAME, STAGE_NAME, RESULT_NAME)) {
            try {
                if (readFile(fn, missingOk = true) != null) {
                    removeFile(fn)
                    val gone = readFile(fn, missingOk = true) == null
                    log("[CLEAN] /tmp/jiritsu/$fn removed=$gone")
                }
            } catch (e: Exception) {
                log("[WARN] Cleanup failed for $fn: ${e.message}")
            }
        }
    }

    suspend fun runModule(payload: VerifiedPayload): String {
        val digest = payload.sha256
        try {
            log("[STAGE] Writing ${payload.name} (${payload.bytes.size} B) -> $STAGE_NAME...")
            writeFile(STAGE_NAME, payload.bytes)
            val back = readFile(STAGE_NAME) ?: throw RuntimeException("Stage readback returned null")
            val backSha = ElfVerifier.sha256Hex(back)
            if (!backSha.equals(digest, ignoreCase = true)) {
                throw RuntimeException("Stage SHA-256 mismatch -- nothing triggered!")
            }
            log("[STAGE] Full SHA-256 readback verified (${backSha.take(16)}...).")

            log("[EXEC] Triggering $TRIGGER_NAME (100% RAM-only)...")
            writeFile(TRIGGER_NAME, payload.bytes)

            var resultBytes: ByteArray? = null
            for (poll in 0 until 120) {
                val r = readFile(RESULT_NAME, missingOk = true)
                if (r != null && r.isNotEmpty()) {
                    resultBytes = r
                    break
                }
                delay(500)
            }
            val raw = resultBytes ?: throw RuntimeException("Timed out waiting for $RESULT_NAME from camera")
            return String(raw, Charsets.UTF_8)
        } finally {
            cleanupScratch()
        }
    }

    fun close() {
        val t = svcTransport
        svcTransport = null
        if (t != null) {
            if (healthy) {
                try {
                    t.stopSenser()
                } catch (_: Exception) {
                }
            }
            t.close()
        }
    }
}
