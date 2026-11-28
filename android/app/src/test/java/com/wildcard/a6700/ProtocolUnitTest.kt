package com.wildcard.a6700

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class ProtocolUnitTest {

    @Test
    fun senserKeysMatchPmcaReExactly() {
        assertEquals(3, SonySenserCrypto.senserKeysSha1.size)
        assertEquals(3, SonySenserCrypto.senserKeysSha256.size)
        SonySenserCrypto.senserKeysSha1.forEach { assertEquals(512, it.size) }
        SonySenserCrypto.senserKeysSha256.forEach { assertEquals(512, it.size) }

        val allSha1 = SonySenserCrypto.senserKeysSha1.reduce { a, b -> a + b }
        val allSha256 = SonySenserCrypto.senserKeysSha256.reduce { a, b -> a + b }
        assertEquals("ea06a29298bd3a0ea8e28367d157a557c0be067b6162da1e42d441de898ddf94", ElfVerifier.sha256Hex(allSha1))
        assertEquals("d58fd038c022536d9abc496ec32156cc1fd0fad274de25192b5ebc49a95caa1f", ElfVerifier.sha256Hex(allSha256))
    }

    @Test
    fun sha1FaultyMatchesPmcaReVectors() {
        val d4 = SonySenserCrypto.sha1Faulty(byteArrayOf(1, 2, 3, 4))
        assertEquals("12dada1fff4d4787ade3333147202c3b443e376f", d4.joinToString("") { "%02x".format(it) })

        val chal = ByteArray(512) { (it and 0xFF).toByte() }
        val d1024 = SonySenserCrypto.sha1Faulty(chal + SonySenserCrypto.senserKeysSha1[0])
        assertEquals("51a0e204b4ef83536e323fd0fc3abfa94db41b86", d1024.joinToString("") { "%02x".format(it) })

        val s256 = SonySenserCrypto.sha256(chal + SonySenserCrypto.senserKeysSha256[0])
        assertEquals("de3a9fe3811f4b70288c064b748eabd0f690ab80a2aca1cd87ad38bc61629c70", s256.joinToString("") { "%02x".format(it) })
    }

    @Test
    fun authPacketAndSenserHeaderRoundTrip() {
        val pkt = SonySenserCrypto.packAuthPacket(1, byteArrayOf(0xAA.toByte()))
        assertEquals(516, pkt.size)
        assertEquals(0xFF.toByte(), pkt[0])
        assertEquals(0xFE.toByte(), pkt[1])
        val (ret, payload) = SonySenserCrypto.unpackAuthPacket(pkt)
        assertEquals(1, ret)
        assertEquals(512, payload.size)
        assertEquals(0xAA.toByte(), payload[0])

        val sh = SonyUsbSession.packSenserHeader(0x12345, 0x40, 7)
        val dec = SonyUsbSession.unpackSenserHeader(sh)
        assertEquals(0x12345, dec.size)
        assertEquals(0x40, dec.pFunc)
        assertEquals(7, dec.sequence)
        assertEquals(0, dec.response)
    }

    @Test
    fun bundledPayloadsPassElfAndManifestVerification() {
        val assetsDir = File("src/main/assets/payloads")
        assertTrue("Missing assets/payloads dir at ${assetsDir.absolutePath}", assetsDir.isDirectory)
        val manifest = ElfVerifier.parseManifestSha256(File(assetsDir, "manifest.json").readText())
        for (name in listOf("a6700_looks_pack_ram.so", "a6700_og_menu_ram.so", "a6700_cc_restore_stock.so")) {
            val f = File(assetsDir, name)
            assertTrue("Missing $name", f.isFile)
            val expected = manifest[name] ?: error("$name missing from manifest.json")
            val verified = ElfVerifier.verify(name, f.readBytes(), expected)
            assertTrue(verified.bytes.size < ElfVerifier.MAX_BLOB_SIZE)
            assertTrue(verified.dtInit > 0L)
        }
    }
}
