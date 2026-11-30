package com.wildcard.a6700

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbManager
import android.os.Build
import android.os.Bundle
import android.view.View
import android.view.WindowManager
import android.widget.ScrollView
import android.widget.TextView
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.ContextCompat
import androidx.lifecycle.lifecycleScope
import com.google.android.material.button.MaterialButton
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull

class MainActivity : AppCompatActivity() {

    companion object {
        private const val ACTION_USB_PERMISSION = "com.wildcard.a6700.USB_PERMISSION"
        private const val PAYLOAD_LOOKS = "a6700_looks_pack_ram.so"
        private const val PAYLOAD_MENUS = "a6700_og_menu_ram.so"
        private const val PAYLOAD_RESTORE = "a6700_cc_restore_stock.so"
    }

    private lateinit var usbManager: UsbManager
    private lateinit var tvUsbStatus: TextView
    private lateinit var tvLog: TextView
    private lateinit var scrollLog: ScrollView
    private lateinit var btnLoad: MaterialButton
    private lateinit var btnClean: MaterialButton
    private lateinit var btnRestore: MaterialButton
    private lateinit var btnSelfTest: MaterialButton

    private var busy = false
    private var pendingPermDeviceId: Int? = null
    private var pendingPermDeferred: CompletableDeferred<Boolean>? = null

    private val usbReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            when (intent.action) {
                ACTION_USB_PERMISSION -> {
                    val dev = extractUsbDevice(intent)
                    val granted = intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false)
                    val wanted = pendingPermDeviceId
                    if (wanted != null && (dev == null || dev.deviceId == wanted)) {
                        pendingPermDeferred?.complete(granted)
                        pendingPermDeferred = null
                        pendingPermDeviceId = null
                    }
                    refreshUsbStatus()
                }
                UsbManager.ACTION_USB_DEVICE_ATTACHED,
                UsbManager.ACTION_USB_DEVICE_DETACHED -> {
                    refreshUsbStatus()
                }
            }
        }
    }

    @Suppress("DEPRECATION")
    private fun extractUsbDevice(intent: Intent): UsbDevice? {
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            intent.getParcelableExtra(UsbManager.EXTRA_DEVICE, UsbDevice::class.java)
        } else {
            intent.getParcelableExtra(UsbManager.EXTRA_DEVICE)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_main)

        usbManager = getSystemService(Context.USB_SERVICE) as UsbManager
        tvUsbStatus = findViewById(R.id.tvUsbStatus)
        tvLog = findViewById(R.id.tvLog)
        scrollLog = findViewById(R.id.scrollLog)
        btnLoad = findViewById(R.id.btnLoadWildcard)
        btnClean = findViewById(R.id.btnClean)
        btnRestore = findViewById(R.id.btnRestoreLooks)
        btnSelfTest = findViewById(R.id.btnSelfTest)

        val filter = IntentFilter().apply {
            addAction(ACTION_USB_PERMISSION)
            addAction(UsbManager.ACTION_USB_DEVICE_ATTACHED)
            addAction(UsbManager.ACTION_USB_DEVICE_DETACHED)
        }
        ContextCompat.registerReceiver(this, usbReceiver, filter, ContextCompat.RECEIVER_NOT_EXPORTED)

        btnLoad.setOnClickListener { runLoadWildcard() }
        btnClean.setOnClickListener { runCleanScratch() }
        btnRestore.setOnClickListener { runRestoreLooks() }
        btnSelfTest.setOnClickListener { runOfflineSelfTest() }

        appendLog("Project Wildcard a6700 (Android USB-OTG v2.2.0)")
        appendLog("100% Zero-Flash RAM-Only · Sony ILCE-6700 FW v2.00")
        appendLog("--------------------------------------------------")
        refreshUsbStatus()
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        refreshUsbStatus()
    }

    override fun onDestroy() {
        super.onDestroy()
        try {
            unregisterReceiver(usbReceiver)
        } catch (_: Exception) {
        }
    }

    private fun refreshUsbStatus() {
        val sony = usbManager.deviceList.values.filter { it.vendorId == SonyUsbSession.SONY_VID }
        val svc = sony.firstOrNull { it.productId == SonyUsbSession.SVC_PID }
        val msc = sony.firstOrNull { it.productId == SonyUsbSession.MSC_PID }
        when {
            svc != null -> {
                tvUsbStatus.text = "USB Ready: Sony Service Mode (054C:0336)"
                tvUsbStatus.setTextColor(ContextCompat.getColor(this, R.color.status_ready))
            }
            msc != null -> {
                tvUsbStatus.text = "USB Ready: Sony ILCE-6700 MSC (054C:0E76)"
                tvUsbStatus.setTextColor(ContextCompat.getColor(this, R.color.status_ready))
            }
            sony.isNotEmpty() -> {
                val p = sony.first()
                tvUsbStatus.text = "USB Detected: Sony 054C:${"%04X".format(p.productId)}"
                tvUsbStatus.setTextColor(ContextCompat.getColor(this, R.color.status_wait))
            }
            else -> {
                tvUsbStatus.text = "USB Status: Waiting for Sony a6700 (MSC)..."
                tvUsbStatus.setTextColor(ContextCompat.getColor(this, R.color.status_wait))
            }
        }
    }

    private fun appendLog(line: String) {
        runOnUiThread {
            if (tvLog.text.isNotEmpty()) tvLog.append("\n")
            tvLog.append(line)
            scrollLog.post { scrollLog.fullScroll(View.FOCUS_DOWN) }
        }
    }

    private fun setBusy(active: Boolean) {
        runOnUiThread {
            busy = active
            btnLoad.isEnabled = !active
            btnClean.isEnabled = !active
            btnRestore.isEnabled = !active
            btnSelfTest.isEnabled = !active
            if (active) {
                window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
            } else {
                window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
            }
        }
    }

    private suspend fun requestUsbPermissionAwait(device: UsbDevice): Boolean {
        if (usbManager.hasPermission(device)) return true
        val deferred = CompletableDeferred<Boolean>()
        withContext(Dispatchers.Main) {
            pendingPermDeviceId = device.deviceId
            pendingPermDeferred = deferred
            val intent = Intent(ACTION_USB_PERMISSION).setPackage(packageName)
            val flags = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_MUTABLE
            } else {
                PendingIntent.FLAG_UPDATE_CURRENT
            }
            val pi = PendingIntent.getBroadcast(this@MainActivity, device.deviceId, intent, flags)
            usbManager.requestPermission(device, pi)
        }
        return withTimeoutOrNull(35_000L) { deferred.await() } ?: false
    }

    private fun loadVerifiedPayload(fileName: String, manifestMap: Map<String, String>): VerifiedPayload {
        val bytes = assets.open("payloads/$fileName").use { it.readBytes() }
        val expectedSha = manifestMap[fileName]
            ?: throw IllegalStateException("$fileName missing from bundled manifest.json")
        return ElfVerifier.verify(fileName, bytes, expectedSha)
    }

    private fun loadManifestMap(): Map<String, String> {
        val txt = assets.open("payloads/manifest.json").bufferedReader(Charsets.UTF_8).use { it.readText() }
        return ElfVerifier.parseManifestSha256(txt)
    }

    private fun runOfflineSelfTest() {
        if (busy) return
        setBusy(true)
        lifecycleScope.launch(Dispatchers.IO) {
            try {
                appendLog("\n=== OFFLINE SELF-TEST (0 USB CALLS) ===")
                val manifest = loadManifestMap()
                for (fn in listOf(PAYLOAD_LOOKS, PAYLOAD_MENUS, PAYLOAD_RESTORE)) {
                    val v = loadVerifiedPayload(fn, manifest)
                    appendLog("[OK] ${v.name}: ${v.bytes.size} B, DT_INIT=0x${v.dtInit.toString(16)}, DT_NEEDED=0, sha256=${v.sha256.take(16)}...")
                }
                val h = SonySenserCrypto.sha1Faulty("test".toByteArray(Charsets.US_ASCII))
                appendLog("[OK] Senser crypto ready (sha1Faulty=${h.size}B, keys=3x512B SHA1 + 3x512B SHA256)")
                appendLog("=== SELF-TEST PASSED ===")
            } catch (e: Exception) {
                appendLog("[ERROR] Self-test failed: ${e.message}")
            } finally {
                setBusy(false)
            }
        }
    }

    private fun runLoadWildcard() {
        if (busy) return
        setBusy(true)
        lifecycleScope.launch(Dispatchers.IO) {
            val session = SonyUsbSession(usbManager, ::requestUsbPermissionAwait, ::appendLog)
            try {
                appendLog("\n=== LOADING PROJECT WILDCARD a6700 ===")
                val manifest = loadManifestMap()
                val looks = loadVerifiedPayload(PAYLOAD_LOOKS, manifest)
                val menus = loadVerifiedPayload(PAYLOAD_MENUS, manifest)
                appendLog("[PREFLIGHT] Verified ${looks.name} (${looks.bytes.size} B) & ${menus.name} (${menus.bytes.size} B)")

                session.connect()
                session.checkEmptyPreflight()

                val steps = listOf(
                    "Creative Looks Pack (Stock / FX2 / Fuji 8-Sim)" to looks,
                    "Native Wildcard + Creative Looks Menus" to menus,
                )
                for ((idx, pair) in steps.withIndex()) {
                    val (title, payload) = pair
                    appendLog("\n--- [STEP ${idx + 1}/2] $title ---")
                    val report = session.runModule(payload)
                    appendLog(report.trim())
                    printRecoveryHints(report)
                    val ok = report.contains("RESULT=APPLY_OK") ||
                        report.contains("RESULT=ALREADY_APPLIED") ||
                        report.contains("RESULT=ALREADY_INSTALLED")
                    if (!ok) {
                        throw RuntimeException("Step ${idx + 1} did not report APPLY_OK / ALREADY_INSTALLED.")
                    }
                }

                appendLog("\n==================================================")
                appendLog("PROJECT WILDCARD a6700 IS LIVE IN CAMERA RAM!")
                appendLog("You can unplug USB now. Open camera menus:")
                appendLog("  1. Setup -> Operation Customize -> Wildcard")
                appendLog("     (Open Gate 3:2 | 3:2 Playback | SD Bypass | Shutter | Cine EI)")
                appendLog("  2. Exposure/Color -> Color/Tone -> Creative Looks")
                appendLog("     (Stock | FX2 FL2/FL3 | Fujifilm 8-Sim + Rec WB notes)")
                appendLog("  3. Shooting -> Shooting Display -> De-Squeeze Display")
                appendLog("     (Hardware 1.3x anamorphic de-squeeze 2.31:1; OFF by default)")
                appendLog("==================================================")
            } catch (e: Exception) {
                appendLog("[ERROR] ${e.message}")
            } finally {
                session.close()
                setBusy(false)
                runOnUiThread { refreshUsbStatus() }
            }
        }
    }

    private fun runRestoreLooks() {
        if (busy) return
        setBusy(true)
        lifecycleScope.launch(Dispatchers.IO) {
            val session = SonyUsbSession(usbManager, ::requestUsbPermissionAwait, ::appendLog)
            try {
                appendLog("\n=== RESTORING FACTORY STOCK CREATIVE LOOKS ===")
                val manifest = loadManifestMap()
                val restore = loadVerifiedPayload(PAYLOAD_RESTORE, manifest)
                session.connect()
                session.checkEmptyPreflight()
                val report = session.runModule(restore)
                appendLog(report.trim())
                appendLog("[OK] Creative Looks restored to 100% factory stock. Power OFF normally once.")
            } catch (e: Exception) {
                appendLog("[ERROR] ${e.message}")
            } finally {
                session.close()
                setBusy(false)
                runOnUiThread { refreshUsbStatus() }
            }
        }
    }

    private fun runCleanScratch() {
        if (busy) return
        setBusy(true)
        lifecycleScope.launch(Dispatchers.IO) {
            val session = SonyUsbSession(usbManager, ::requestUsbPermissionAwait, ::appendLog)
            try {
                appendLog("\n=== CLEANING /tmp/jiritsu/ SCRATCH FILES ===")
                session.connect()
                session.cleanupScratch()
                appendLog("[OK] /tmp/jiritsu/ is clean.")
            } catch (e: Exception) {
                appendLog("[ERROR] ${e.message}")
            } finally {
                session.close()
                setBusy(false)
                runOnUiThread { refreshUsbStatus() }
            }
        }
    }

    private fun printRecoveryHints(report: String) {
        if (report.contains("dmm_57f_already_divided") || report.contains("sizetbl_guards_uninitialized")) {
            appendLog(
                "[HINT] Camera was in Movie mode before plugging USB.\n" +
                    "       Turn camera OFF -> pull battery 10s -> leave Mode Dial on Photo/Stills ->\n" +
                    "       turn ON -> plug USB-OTG (MSC) -> tap Load again."
            )
        }
    }
}
