package com.stickos.studio

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.hardware.usb.UsbConstants
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbDeviceConnection
import android.hardware.usb.UsbEndpoint
import android.hardware.usb.UsbInterface
import android.hardware.usb.UsbManager
import android.os.Build
import android.util.Base64
import android.webkit.JavascriptInterface
import android.webkit.WebView
import androidx.core.content.ContextCompat
import com.hoho.android.usbserial.driver.CdcAcmSerialDriver
import com.hoho.android.usbserial.driver.Ch34xSerialDriver
import com.hoho.android.usbserial.driver.Cp21xxSerialDriver
import com.hoho.android.usbserial.driver.FtdiSerialDriver
import com.hoho.android.usbserial.driver.ProbeTable
import com.hoho.android.usbserial.driver.UsbSerialDriver
import com.hoho.android.usbserial.driver.UsbSerialPort
import com.hoho.android.usbserial.driver.UsbSerialProber
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean

/**
 * Native Android USB-C OTG bridge exposed to StickOS Studio as `window.StickOSAndroid`.
 *  - StickS3 (VID 0x303A / PID 0x4001): Direct WebUSB Vendor Bulk Interface (Interface 2, EP3 IN/OUT)
 *  - Plus2 (CH9102) & Generic ESP32 (CP210x / CH340 / FTDI / CDC-ACM): usb-serial-for-android @ 115200+
 */
class UsbBridge(
    private val context: Context,
    private val webView: WebView
) {
    companion object {
        private const val ACTION_USB_PERMISSION = "com.stickos.studio.USB_PERMISSION"
        private const val S3_VID = 0x303A
        private const val S3_PID_STUDIO = 0x4001
        private const val S3_VENDOR_IFACE = 2
        private const val MAGIC_0: Byte = 0x53 // 'S'
        private const val MAGIC_1: Byte = 0x54 // 'T'
    }

    private val usbManager = context.getSystemService(Context.USB_SERVICE) as UsbManager
    private val s3Executor = Executors.newSingleThreadExecutor()
    private val serialTxExecutor = Executors.newSingleThreadExecutor()

    // Active StickS3 Bulk session
    @Volatile private var s3Device: UsbDevice? = null
    @Volatile private var s3Conn: UsbDeviceConnection? = null
    @Volatile private var s3Iface: UsbInterface? = null
    @Volatile private var s3EpOut: UsbEndpoint? = null
    @Volatile private var s3EpIn: UsbEndpoint? = null

    // Active USB-Serial sessions keyed by role ("plus2" or "esp32")
    private class SerialSession(
        val device: UsbDevice,
        val port: UsbSerialPort,
        val running: AtomicBoolean = AtomicBoolean(true)
    )
    private val serialSessions = ConcurrentHashMap<String, SerialSession>()

    // Pending USB permission callback
    private data class PendingPerm(
        val deviceId: Int,
        val onGranted: (UsbDevice) -> Unit,
        val onDenied: (String) -> Unit
    )
    @Volatile private var pendingPerm: PendingPerm? = null

    private val customProber: UsbSerialProber by lazy {
        val table = ProbeTable()
        table.addProduct(0x1A86, 0x55D4, CdcAcmSerialDriver::class.java) // WCH CH9102 / CH343 (M5StickC Plus2)
        table.addProduct(0x303A, 0x1001, CdcAcmSerialDriver::class.java) // Espressif Native USB-Serial/JTAG
        table.addProduct(0x1A86, 0x7523, Ch34xSerialDriver::class.java)  // CH340
        table.addProduct(0x10C4, 0xEA60, Cp21xxSerialDriver::class.java) // CP2102 / CP2104
        table.addProduct(0x0403, 0x6001, FtdiSerialDriver::class.java)   // FT232R
        UsbSerialProber(table)
    }

    private val usbReceiver = object : BroadcastReceiver() {
        override fun onReceive(ctx: Context, intent: Intent) {
            val dev: UsbDevice? = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                intent.getParcelableExtra(UsbManager.EXTRA_DEVICE, UsbDevice::class.java)
            } else {
                @Suppress("DEPRECATION")
                intent.getParcelableExtra(UsbManager.EXTRA_DEVICE)
            }
            when (intent.action) {
                ACTION_USB_PERMISSION -> {
                    val granted = intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false)
                    val p = pendingPerm
                    pendingPerm = null
                    if (p != null) {
                        if (granted && dev != null) p.onGranted(dev)
                        else p.onDenied("USB permission denied by user")
                    }
                }
                UsbManager.ACTION_USB_DEVICE_DETACHED -> {
                    if (dev == null) return
                    if (s3Device?.deviceId == dev.deviceId) {
                        disconnectS3()
                        emitEvent("s3_disconnect", "")
                    }
                    for ((role, sess) in serialSessions.entries.toList()) {
                        if (sess.device.deviceId == dev.deviceId) {
                            disconnectSerial(role)
                            emitEvent("serial_disconnect_$role", "")
                        }
                    }
                }
            }
        }
    }

    fun register() {
        val filter = IntentFilter().apply {
            addAction(ACTION_USB_PERMISSION)
            addAction(UsbManager.ACTION_USB_DEVICE_DETACHED)
        }
        ContextCompat.registerReceiver(context, usbReceiver, filter, ContextCompat.RECEIVER_NOT_EXPORTED)
    }

    fun unregister() {
        try { context.unregisterReceiver(usbReceiver) } catch (_: Exception) {}
        disconnectS3()
        for (role in serialSessions.keys.toList()) disconnectSerial(role)
        s3Executor.shutdownNow()
        serialTxExecutor.shutdownNow()
    }

    private fun resolveCb(cbId: Int, ok: Boolean, value: String) {
        val esc = value
            .replace("\\", "\\\\")
            .replace("'", "\\'")
            .replace("\n", "\\n")
            .replace("\r", "")
        webView.post {
            webView.evaluateJavascript("window.__stickosCb && window.__stickosCb($cbId, $ok, '$esc');", null)
        }
    }

    private fun emitEvent(type: String, payload: String) {
        val esc = payload.replace("\\", "\\\\").replace("'", "\\'")
        webView.post {
            webView.evaluateJavascript("window.__stickosEvent && window.__stickosEvent('$type', '$esc');", null)
        }
    }

    private fun requestUsbPermission(dev: UsbDevice, onGranted: (UsbDevice) -> Unit, onDenied: (String) -> Unit) {
        if (usbManager.hasPermission(dev)) {
            onGranted(dev)
            return
        }
        pendingPerm = PendingPerm(dev.deviceId, onGranted, onDenied)
        val intent = Intent(ACTION_USB_PERMISSION).setPackage(context.packageName)
        val flags = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) PendingIntent.FLAG_MUTABLE else 0
        val pi = PendingIntent.getBroadcast(context, dev.deviceId, intent, flags)
        usbManager.requestPermission(dev, pi)
    }

    // =========================================================================
    // StickS3 Native USB Bulk (VID 0x303A / PID 0x4001)
    // =========================================================================

    @JavascriptInterface
    fun connectS3(cbId: Int) {
        val dev = usbManager.deviceList.values.firstOrNull {
            it.vendorId == S3_VID && it.productId == S3_PID_STUDIO
        }
        if (dev == null) {
            resolveCb(cbId, false, "No M5StickS3 (0x303A:0x4001) detected on USB-C OTG")
            return
        }
        requestUsbPermission(
            dev,
            onGranted = { grantedDev ->
                s3Executor.execute {
                    try {
                        openS3Internal(grantedDev)
                        resolveCb(cbId, true, "OK")
                    } catch (e: Exception) {
                        disconnectS3()
                        resolveCb(cbId, false, e.message ?: "Failed to open StickS3 USB")
                    }
                }
            },
            onDenied = { msg -> resolveCb(cbId, false, msg) }
        )
    }

    private fun openS3Internal(dev: UsbDevice) {
        disconnectS3()
        val conn = usbManager.openDevice(dev) ?: throw IOException("UsbManager.openDevice() returned null")

        // Prefer interface 2 (StickOS TinyUSB Vendor WebUSB); fallback to any vendor-class bulk interface
        var chosenIface: UsbInterface? = if (dev.interfaceCount > S3_VENDOR_IFACE) dev.getInterface(S3_VENDOR_IFACE) else null
        if (chosenIface == null || !hasBulkPair(chosenIface)) {
            chosenIface = (0 until dev.interfaceCount)
                .map { dev.getInterface(it) }
                .firstOrNull { it.interfaceClass == UsbConstants.USB_CLASS_VENDOR_SPEC && hasBulkPair(it) }
        }
        val iface = chosenIface ?: throw IOException("StickOS Vendor bulk interface not found")
        if (!conn.claimInterface(iface, true)) {
            conn.close()
            throw IOException("Failed to claim USB interface ${iface.id}")
        }

        var epOut: UsbEndpoint? = null
        var epIn: UsbEndpoint? = null
        for (i in 0 until iface.endpointCount) {
            val ep = iface.getEndpoint(i)
            if (ep.type == UsbConstants.USB_ENDPOINT_XFER_BULK) {
                if (ep.direction == UsbConstants.USB_DIR_OUT) epOut = ep
                else if (ep.direction == UsbConstants.USB_DIR_IN) epIn = ep
            }
        }
        if (epOut == null || epIn == null) {
            conn.releaseInterface(iface)
            conn.close()
            throw IOException("Bulk IN/OUT endpoints missing on interface ${iface.id}")
        }

        s3Device = dev
        s3Conn = conn
        s3Iface = iface
        s3EpOut = epOut
        s3EpIn = epIn
    }

    private fun hasBulkPair(iface: UsbInterface): Boolean {
        var hasIn = false
        var hasOut = false
        for (i in 0 until iface.endpointCount) {
            val ep = iface.getEndpoint(i)
            if (ep.type == UsbConstants.USB_ENDPOINT_XFER_BULK) {
                if (ep.direction == UsbConstants.USB_DIR_IN) hasIn = true
                if (ep.direction == UsbConstants.USB_DIR_OUT) hasOut = true
            }
        }
        return hasIn && hasOut
    }

    @JavascriptInterface
    fun disconnectS3() {
        val c = s3Conn
        val f = s3Iface
        s3Conn = null; s3Iface = null; s3EpOut = null; s3EpIn = null; s3Device = null
        try { if (c != null && f != null) c.releaseInterface(f) } catch (_: Exception) {}
        try { c?.close() } catch (_: Exception) {}
    }

    @JavascriptInterface
    fun s3Command(cbId: Int, cmd: Int, payloadB64: String) {
        s3Executor.execute {
            try {
                val conn = s3Conn ?: throw IOException("StickS3 not connected")
                val epOut = s3EpOut ?: throw IOException("StickS3 EP_OUT missing")
                val epIn = s3EpIn ?: throw IOException("StickS3 EP_IN missing")

                val payload = if (payloadB64.isEmpty()) ByteArray(0) else Base64.decode(payloadB64, Base64.DEFAULT)
                val pkt = ByteArray(8 + payload.size)
                pkt[0] = MAGIC_0
                pkt[1] = MAGIC_1
                pkt[2] = (cmd and 0xFF).toByte()
                pkt[3] = 0
                ByteBuffer.wrap(pkt, 4, 4).order(ByteOrder.LITTLE_ENDIAN).putInt(payload.size)
                if (payload.isNotEmpty()) System.arraycopy(payload, 0, pkt, 8, payload.size)

                // Send in 512-byte chunks matching StickOS TinyUSB bulk FIFO
                var off = 0
                while (off < pkt.size) {
                    val len = minOf(512, pkt.size - off)
                    val slice = pkt.copyOfRange(off, off + len)
                    val wrote = conn.bulkTransfer(epOut, slice, len, 3000)
                    if (wrote < 0) throw IOException("USB Bulk OUT failed ($wrote)")
                    off += wrote
                }

                val hdr = readExactS3(conn, epIn, 8)
                if (hdr[0] != MAGIC_0 || hdr[1] != MAGIC_1) {
                    throw IOException("Bad StickS3 response magic")
                }
                val status = hdr[3].toInt() and 0xFF
                val respLen = ByteBuffer.wrap(hdr, 4, 4).order(ByteOrder.LITTLE_ENDIAN).int
                if (respLen < 0 || respLen > 512 * 1024) throw IOException("Invalid response size $respLen")

                val data = if (respLen > 0) readExactS3(conn, epIn, respLen) else ByteArray(0)
                if (status != 0) throw IOException("StickS3 returned status $status")

                val b64 = Base64.encodeToString(data, Base64.NO_WRAP)
                resolveCb(cbId, true, b64)
            } catch (e: Exception) {
                resolveCb(cbId, false, e.message ?: "StickS3 transfer error")
            }
        }
    }

    private fun readExactS3(conn: UsbDeviceConnection, epIn: UsbEndpoint, total: Int): ByteArray {
        val out = ByteArray(total)
        val tmp = ByteArray(minOf(4096, maxOf(64, total)))
        var off = 0
        while (off < total) {
            val want = minOf(tmp.size, total - off)
            val got = conn.bulkTransfer(epIn, tmp, want, 3500)
            if (got < 0) throw IOException("USB Bulk IN timeout/error ($got at $off/$total)")
            if (got > 0) {
                System.arraycopy(tmp, 0, out, off, got)
                off += got
            }
        }
        return out
    }

    // =========================================================================
    // Plus2 (CH9102) & Generic ESP32 Native USB-Serial
    // =========================================================================

    private fun findSerialDriver(): UsbSerialDriver? {
        val all = mutableListOf<UsbSerialDriver>()
        all.addAll(UsbSerialProber.getDefaultProber().findAllDrivers(usbManager))
        for (d in customProber.findAllDrivers(usbManager)) {
            if (all.none { it.device.deviceId == d.device.deviceId }) all.add(d)
        }
        // Prefer non-StickS3-Studio devices (e.g. Plus2 CH9102, CP210x, CH340)
        return all.firstOrNull { !(it.device.vendorId == S3_VID && it.device.productId == S3_PID_STUDIO) }
            ?: all.firstOrNull()
    }

    @JavascriptInterface
    fun connectSerial(cbId: Int, role: String, baudRate: Int) {
        val driver = findSerialDriver()
        if (driver == null) {
            resolveCb(cbId, false, "No USB-Serial ESP32 / Plus2 detected on USB-C OTG")
            return
        }
        requestUsbPermission(
            driver.device,
            onGranted = {
                serialTxExecutor.execute {
                    try {
                        disconnectSerial(role)
                        val conn = usbManager.openDevice(driver.device)
                            ?: throw IOException("Failed to open USB-Serial device")
                        val port = driver.ports.firstOrNull()
                            ?: throw IOException("No serial ports on USB device")
                        port.open(conn)
                        port.setParameters(baudRate, 8, UsbSerialPort.STOPBITS_1, UsbSerialPort.PARITY_NONE)
                        try { port.dtr = false; port.rts = false } catch (_: Exception) {}

                        val session = SerialSession(driver.device, port)
                        serialSessions[role] = session
                        Thread({
                            val buf = ByteArray(1024)
                            while (session.running.get()) {
                                try {
                                    val n = port.read(buf, 250)
                                    if (n > 0) {
                                        val b64 = Base64.encodeToString(buf.copyOf(n), Base64.NO_WRAP)
                                        emitEvent("serial_rx_$role", b64)
                                    }
                                } catch (_: IOException) {
                                    if (session.running.get()) {
                                        disconnectSerial(role)
                                        emitEvent("serial_disconnect_$role", "")
                                    }
                                    break
                                }
                            }
                        }, "StickOS-Ser-$role").start()

                        resolveCb(cbId, true, "OK")
                    } catch (e: Exception) {
                        disconnectSerial(role)
                        resolveCb(cbId, false, e.message ?: "Serial open failed")
                    }
                }
            },
            onDenied = { msg -> resolveCb(cbId, false, msg) }
        )
    }

    @JavascriptInterface
    fun writeSerial(role: String, dataB64: String) {
        val sess = serialSessions[role] ?: return
        val bytes = Base64.decode(dataB64, Base64.DEFAULT)
        serialTxExecutor.execute {
            try {
                sess.port.write(bytes, 1500)
            } catch (_: Exception) {}
        }
    }

    @JavascriptInterface
    fun resetSerial(role: String) {
        val sess = serialSessions[role] ?: return
        serialTxExecutor.execute {
            try {
                sess.port.dtr = false
                sess.port.rts = true
                Thread.sleep(120)
                sess.port.rts = false
            } catch (_: Exception) {}
        }
    }

    @JavascriptInterface
    fun disconnectSerial(role: String) {
        val sess = serialSessions.remove(role) ?: return
        sess.running.set(false)
        try { sess.port.close() } catch (_: Exception) {}
    }
}
