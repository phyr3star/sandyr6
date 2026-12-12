package com.sandyr6.halotcompanion

import android.util.Base64
import org.json.JSONObject
import java.io.BufferedInputStream
import java.io.ByteArrayOutputStream
import java.io.DataInputStream
import java.io.OutputStream
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.NetworkInterface
import java.net.ServerSocket
import java.net.Socket
import java.net.SocketTimeoutException
import java.security.MessageDigest
import java.security.SecureRandom
import java.util.Locale
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors
import java.util.concurrent.RejectedExecutionException
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicLong
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

data class DiscoveredPrinter(
    val ip: String,
    val port: Int,
    val name: String,
    val source: String
)

data class PrinterFileEntry(
    val name: String,
    val sizeBytes: Long
)

data class HalotPrinterStatus(
    val connected: Boolean = false,
    val authenticated: Boolean = true,
    val tokenError: Boolean = false,
    val machineName: String = "HALOT-R6",
    val firmware: String = "--",
    val state: String = "Disconnected",
    val activeFile: String = "",
    val currentLayer: Int = 0,
    val totalLayers: Int = 0,
    val progressPercent: Double = 0.0,
    val remainingSec: Int = 0,
    val zPosMm: Double = 0.0,
    val ledTempC: Double = 0.0,
    val layerThicknessMm: Double = 0.0,
    val resinName: String = "",
    val cameraState: Int = -1,
    val printMode: Int = -1,
    val exposureSec: Double = 0.0,
    val bottomExposureSec: Double = 0.0,
    val lightOffSec: Double = 0.0,
    val liftHeightMm: Double = 0.0,
    val liftSpeedMmM: Double = 0.0,
    val bottomLayers: Int = 0,
    val hasZPos: Boolean = false,
    val hasLedTemp: Boolean = false,
    val hasPrintParams: Boolean = false,
    val txPackets: Long = 0,
    val rxPackets: Long = 0,
    val rttMs: Double = -1.0,
    val lastRxPreview: String = ""
)

data class LivePrintParams(
    val normalExposureSec: Double,
    val bottomExposureSec: Double,
    val lightOffSec: Double,
    val liftHeightMm: Double,
    val liftSpeedMmM: Double,
    val bottomLayers: Int
)

interface HalotWifiListener {
    fun onConnectionChanged(connected: Boolean, message: String)
    fun onStatusUpdated(status: HalotPrinterStatus, history: List<TelemetrySample>)
    fun onTokenError(detail: String)
    fun onFilesUpdated(files: List<PrinterFileEntry>)
    fun onUploadProgress(sent: Long, total: Long, label: String)
    fun onUploadFinished(ok: Boolean, message: String)
    fun onProtocolLog(direction: String, payload: String)
    fun onPrinterDiscovered(printer: DiscoveredPrinter)
    fun onDiscoveryFinished(count: Int)
}

class HalotWifiEngine(private val listener: HalotWifiListener) {

    companion object {
        private const val WS_MAGIC_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
        private const val PROBE_CHUNK_BYTES = 64 * 1024
        private const val STREAM_CHUNK_BYTES = 128 * 1024

        // Strict 100% Offline RFC-1918 / Link-Local / Loopback LAN Guard (zero Creality Cloud!)
        fun isLocalLanAddress(hostOrIp: String): Boolean {
            val s = hostOrIp.trim().lowercase(Locale.US)
            if (s.isEmpty()) return false
            if (s == "localhost" || s == "::1" || s.endsWith(".local") || s.endsWith(".lan")) return true
            val parts = s.split(".")
            if (parts.size != 4) return false
            val nums = parts.map { it.toIntOrNull() ?: return false }
            if (nums.any { it < 0 || it > 255 }) return false
            val (a, b, _, _) = nums
            return when {
                a == 10 -> true
                a == 127 -> true
                a == 192 && b == 168 -> true
                a == 172 && b in 16..31 -> true
                a == 169 && b == 254 -> true
                else -> false
            }
        }

        private fun md5Hex(data: ByteArray): String {
            val md = MessageDigest.getInstance("MD5").digest(data)
            val sb = StringBuilder(32)
            for (b in md) sb.append(String.format(Locale.US, "%02x", b.toInt() and 0xFF))
            return sb.toString()
        }

        private fun sha1Base64(input: String): String {
            val digest = MessageDigest.getInstance("SHA-1").digest(input.toByteArray(Charsets.US_ASCII))
            return Base64.encodeToString(digest, Base64.NO_WRAP)
        }
    }

    private enum class UploadCodec(val label: String) {
        QT_QCOMPRESS("Qt qCompress"),
        RAW_ZLIB("Raw zlib (RFC 1950)"),
        GZIP("Gzip (RFC 1952)"),
        RAW_UNCOMPRESSED("Raw Uncompressed")
    }

    @Volatile var strictLanOnly: Boolean = true
    @Volatile var telemetryEnabled: Boolean = true
    @Volatile var telemetryIntervalMs: Long = 2500L
    @Volatile private var backgroundMode: Boolean = false

    // Bounded dedicated executors (prevents unbounded thread explosion when printer WiFi drops)
    private val connExec: ExecutorService = Executors.newSingleThreadExecutor()
    private val txExec: ExecutorService = Executors.newSingleThreadExecutor()
    private val scanExec: ExecutorService = Executors.newSingleThreadExecutor()
    private val scheduler: ScheduledExecutorService = Executors.newSingleThreadScheduledExecutor()
    private val destroyed = AtomicBoolean(false)
    private val pendingTx = AtomicInteger(0)
    private val connectSeq = AtomicLong(0L)
    private val rng = SecureRandom()
    private val writeLock = Any()
    private val uploadLock = Any()

    @Volatile private var socket: Socket? = null
    @Volatile private var outStream: OutputStream? = null
    private val connectedFlag = AtomicBoolean(false)
    @Volatile private var password: String = ""
    @Volatile private var pollTask: ScheduledFuture<*>? = null
    @Volatile private var uploadAckTask: ScheduledFuture<*>? = null
    @Volatile private var uploadTimeoutTask: ScheduledFuture<*>? = null
    @Volatile private var lastReqSentMs: Long = 0L
    @Volatile private var lastRxMs: Long = 0L

    @Volatile private var status = HalotPrinterStatus()
    private val history = ArrayList<TelemetrySample>(64)
    private val remoteFiles = ArrayList<PrinterFileEntry>()

    // Confirmed-working Creality Halot R6 ACK-paced chunked upload state (guarded by uploadLock)
    @Volatile private var uploading = false
    private var uploadStartAfter = false
    private var uploadWaitingStartAck = false
    private var uploadStreamStarted = false
    private var uploadPrinterCompress = false
    private var uploadCodecLocked = false
    private var uploadWaitingChunkAck = false
    private var uploadCodecQueue: List<UploadCodec> = emptyList()
    private var uploadCodecIdx = 0
    private var uploadFileName = ""
    private var uploadFromNative = false
    private var uploadTotalSize: Long = 0L
    private var uploadBytes: ByteArray = ByteArray(0)
    private var uploadOffset: Long = 0L
    private var uploadGen: Long = 0L

    fun isConnected(): Boolean = connectedFlag.get()
    fun currentStatus(): HalotPrinterStatus = status

    private fun safeSubmit(exec: ExecutorService, task: () -> Unit) {
        if (destroyed.get() || exec.isShutdown) return
        try {
            exec.execute {
                try {
                    task()
                } catch (_: Throwable) {}
            }
        } catch (_: RejectedExecutionException) {}
    }

    private fun safeSchedule(delayMs: Long, task: () -> Unit): ScheduledFuture<*>? {
        if (destroyed.get() || scheduler.isShutdown) return null
        return try {
            scheduler.schedule({
                try {
                    if (!destroyed.get()) task()
                } catch (_: Throwable) {}
            }, delayMs, TimeUnit.MILLISECONDS)
        } catch (_: RejectedExecutionException) {
            null
        }
    }

    fun setBackgroundMode(inBackground: Boolean) {
        if (backgroundMode == inBackground) return
        backgroundMode = inBackground
        if (isConnected()) {
            startPolling()
            if (!inBackground && !uploading) {
                requestStatus()
            }
        }
    }

    fun shutdown() {
        if (!destroyed.compareAndSet(false, true)) return
        disconnect()
        try { scheduler.shutdownNow() } catch (_: Exception) {}
        try { txExec.shutdownNow() } catch (_: Exception) {}
        try { connExec.shutdownNow() } catch (_: Exception) {}
        try { scanExec.shutdownNow() } catch (_: Exception) {}
    }

    fun discoverPrinters(port: Int = 18188) {
        safeSubmit(scanExec) {
            val found = LinkedHashSet<String>()
            val prefixes = LinkedHashSet<String>()
            try {
                val ifaces = NetworkInterface.getNetworkInterfaces()
                while (ifaces != null && ifaces.hasMoreElements()) {
                    val nif = ifaces.nextElement()
                    if (!nif.isUp || nif.isLoopback) continue
                    val addrs = nif.inetAddresses
                    while (addrs.hasMoreElements()) {
                        val a = addrs.nextElement()
                        if (a is Inet4Address) {
                            val ip = a.hostAddress ?: continue
                            if (isLocalLanAddress(ip)) {
                                val dot = ip.lastIndexOf('.')
                                if (dot > 0) prefixes.add(ip.substring(0, dot + 1))
                            }
                        }
                    }
                }
            } catch (_: Exception) {}

            val targets = ArrayList<String>()
            targets.add("127.0.0.1")
            for (p in prefixes) {
                for (h in 1..254) targets.add("$p$h")
            }

            listener.onProtocolLog("INFO", "Scanning ${targets.size} local WiFi LAN hosts on port $port...")
            val pool = Executors.newFixedThreadPool(24)
            try {
                val futures = targets.map { ip ->
                    pool.submit {
                        if (destroyed.get()) return@submit
                        try {
                            Socket().use { s ->
                                s.connect(InetSocketAddress(ip, port), 260)
                                synchronized(found) {
                                    if (found.add(ip)) {
                                        val isSim = ip == "127.0.0.1"
                                        listener.onPrinterDiscovered(
                                            DiscoveredPrinter(
                                                ip = ip,
                                                port = port,
                                                name = if (isSim) "HALOT-R6 (Virtual Sim)" else "HALOT-R6",
                                                source = if (isSim) "Loopback" else "WiFi LAN :$port"
                                            )
                                        )
                                    }
                                }
                            }
                        } catch (_: Exception) {}
                    }
                }
                for (f in futures) {
                    try { f.get(1500, TimeUnit.MILLISECONDS) } catch (_: Exception) {}
                }
            } finally {
                pool.shutdownNow()
            }
            if (!destroyed.get()) listener.onDiscoveryFinished(found.size)
        }
    }

    fun connect(host: String, port: Int, pin: String) {
        if (destroyed.get()) return
        val clean = host.trim()
        if (strictLanOnly && !isLocalLanAddress(clean)) {
            val msg = "Blocked non-LAN host '$clean' (100% Offline Local-LAN Guard active)."
            listener.onProtocolLog("BLOCK", msg)
            listener.onConnectionChanged(false, msg)
            return
        }
        val mySeq = connectSeq.incrementAndGet()
        disconnectInternal(notifyDisconnected = false)
        password = pin
        synchronized(history) { history.clear() }
        status = HalotPrinterStatus(state = "Connecting...")
        listener.onStatusUpdated(status, emptyList())
        listener.onProtocolLog("INFO", "Connecting offline to ws://$clean:$port/ ...")

        safeSubmit(connExec) {
            if (destroyed.get() || connectSeq.get() != mySeq) return@safeSubmit
            try {
                val s = Socket()
                s.tcpNoDelay = true
                s.keepAlive = true
                s.soTimeout = 15000
                s.connect(InetSocketAddress(clean, port), 5000)
                if (destroyed.get() || connectSeq.get() != mySeq) {
                    try { s.close() } catch (_: Exception) {}
                    return@safeSubmit
                }
                val out = s.getOutputStream()
                val inp = DataInputStream(BufferedInputStream(s.getInputStream(), 65536))

                // RFC 6455 WebSocket HTTP/1.1 Upgrade Handshake
                val nonce = ByteArray(16)
                rng.nextBytes(nonce)
                val wsKey = Base64.encodeToString(nonce, Base64.NO_WRAP)
                val expectedAccept = sha1Base64(wsKey + WS_MAGIC_GUID)

                val req = buildString {
                    append("GET / HTTP/1.1\r\n")
                    append("Host: $clean:$port\r\n")
                    append("Upgrade: websocket\r\n")
                    append("Connection: Upgrade\r\n")
                    append("Sec-WebSocket-Key: $wsKey\r\n")
                    append("Sec-WebSocket-Version: 13\r\n")
                    append("User-Agent: SandyR6-HalotR6-Android/0.7-hotfix\r\n\r\n")
                }
                out.write(req.toByteArray(Charsets.US_ASCII))
                out.flush()

                // Read HTTP response headers
                val hdrBytes = ByteArrayOutputStream()
                var matched = 0
                while (hdrBytes.size() < 8192) {
                    val b = inp.read()
                    if (b < 0) throw IllegalStateException("Printer closed connection during handshake.")
                    hdrBytes.write(b)
                    matched = when {
                        (matched == 0 || matched == 2) && b == '\r'.code -> matched + 1
                        (matched == 1 || matched == 3) && b == '\n'.code -> matched + 1
                        b == '\r'.code -> 1
                        else -> 0
                    }
                    if (matched == 4) break
                }
                val hdrStr = hdrBytes.toString("US-ASCII")
                val lines = hdrStr.split("\r\n")
                if (lines.isEmpty() || !lines[0].contains(" 101")) {
                    throw IllegalStateException("WebSocket upgrade rejected: ${lines.firstOrNull() ?: "empty"}")
                }
                var acceptOk = false
                for (i in 1 until lines.size) {
                    val idx = lines[i].indexOf(':')
                    if (idx > 0) {
                        val k = lines[i].substring(0, idx).trim().lowercase(Locale.US)
                        val v = lines[i].substring(idx + 1).trim()
                        if (k == "sec-websocket-accept" && v == expectedAccept) acceptOk = true
                    }
                }
                if (!acceptOk) throw IllegalStateException("Sec-WebSocket-Accept mismatch.")

                socket = s
                outStream = out
                lastRxMs = System.currentTimeMillis()
                pendingTx.set(0)
                connectedFlag.set(true)
                status = status.copy(connected = true, state = "Connected", tokenError = false)
                listener.onConnectionChanged(true, "Connected to ws://$clean:$port (100% offline LAN)")
                listener.onStatusUpdated(status, snapshotHistory())

                // Stagger VERSION_CHECK -> GET_PRINT_STATUS by 180 ms (no TCP coalescing)
                sendJson(JSONObject().put("cmd", "VERSION_CHECK"))
                safeSchedule(180L) {
                    if (isConnected() && !uploading) requestStatus()
                }
                startPolling()

                // Read loop for incoming WebSocket frames (Text 0x01 & Binary 0x02)
                readLoop(inp, mySeq)
            } catch (e: Exception) {
                if (connectSeq.get() != mySeq) return@safeSubmit
                val wasConn = connectedFlag.getAndSet(false)
                cancelUpload()
                stopPolling()
                cleanupSocketAsync()
                val msg = e.message ?: "Connection failed"
                if (!destroyed.get()) {
                    if (wasConn) {
                        listener.onProtocolLog("INFO", "Disconnected: $msg")
                    } else {
                        listener.onProtocolLog("ERR", msg)
                    }
                    status = status.copy(connected = false, state = "Disconnected")
                    listener.onStatusUpdated(status, snapshotHistory())
                    listener.onConnectionChanged(false, "Disconnected: $msg")
                }
            }
        }
    }

    fun disconnect() {
        connectSeq.incrementAndGet()
        disconnectInternal(notifyDisconnected = true)
    }

    private fun disconnectInternal(notifyDisconnected: Boolean) {
        cancelUpload()
        stopPolling()
        val was = connectedFlag.getAndSet(false)
        val oldSock = socket
        val oldOut = outStream
        socket = null
        outStream = null
        // Close asynchronously on a lightweight daemon thread so Main UI Thread NEVER blocks or hits NetworkOnMainThreadException!
        if (oldSock != null || oldOut != null) {
            Thread({
                try {
                    if (was && oldOut != null) {
                        try {
                            synchronized(writeLock) {
                                oldOut.write(byteArrayOf(0x88.toByte(), 0x80.toByte(), 0, 0, 0, 0))
                                oldOut.flush()
                            }
                        } catch (_: Exception) {}
                    }
                } finally {
                    try { oldSock?.close() } catch (_: Exception) {}
                }
            }, "HalotWsClose").apply { isDaemon = true; start() }
        }
        status = status.copy(connected = false, state = "Disconnected")
        if (!destroyed.get()) {
            listener.onStatusUpdated(status, snapshotHistory())
            if (was && notifyDisconnected) {
                listener.onConnectionChanged(false, "Disconnected from Halot R6.")
            }
        }
    }

    private fun cleanupSocketAsync() {
        val oldSock = socket
        socket = null
        outStream = null
        if (oldSock != null) {
            try { oldSock.close() } catch (_: Exception) {}
        }
    }

    private fun startPolling() {
        stopPolling()
        if (destroyed.get() || !telemetryEnabled || scheduler.isShutdown) return
        // In background mode (screen off / switched apps on Funtouch OS 15):
        // gently poll every 10s ONLY if actively printing, or pause polling completely if idle.
        val effectiveInterval = if (backgroundMode) {
            val activePrint = (status.state == "Printing" || status.state == "Paused")
            if (!activePrint) return
            10000L
        } else {
            telemetryIntervalMs.coerceIn(500L, 10000L)
        }
        try {
            pollTask = scheduler.scheduleWithFixedDelay({
                try {
                    if (!destroyed.get() && isConnected() && telemetryEnabled && !uploading && pendingTx.get() <= 1) {
                        requestStatus()
                    }
                } catch (_: Throwable) {}
            }, effectiveInterval, effectiveInterval, TimeUnit.MILLISECONDS)
        } catch (_: RejectedExecutionException) {}
    }

    private fun stopPolling() {
        pollTask?.cancel(false)
        pollTask = null
    }

    fun updateTelemetryRate(intervalMs: Long, enabled: Boolean) {
        telemetryIntervalMs = intervalMs.coerceIn(500L, 10000L)
        telemetryEnabled = enabled
        if (isConnected()) startPolling()
    }

    private fun currentToken(): String =
        if (password.isEmpty()) "" else HalotNative.computeHalotDesToken(password)

    fun requestStatus() {
        if (!isConnected()) return
        lastReqSentMs = System.currentTimeMillis()
        sendJson(JSONObject().put("cmd", "GET_PRINT_STATUS").put("token", currentToken()))
    }

    fun startPrint(fileName: String) {
        if (!isConnected()) return
        val base = fileName.substringAfterLast('/')
        sendJson(JSONObject().put("cmd", "START_PRINT").put("filename", base).put("token", currentToken()))
    }

    fun pauseOrResumePrint() {
        if (!isConnected()) return
        sendJson(JSONObject().put("cmd", "PRINT_PAUSE").put("token", currentToken()))
    }

    fun stopPrint() {
        if (!isConnected()) return
        sendJson(JSONObject().put("cmd", "PRINT_STOP").put("token", currentToken()))
    }

    fun pushLivePrintParams(p: LivePrintParams) {
        if (!isConnected()) return
        val botLayers = p.bottomLayers.coerceIn(1, 10)
        val lightOff = p.lightOffSec.roundToInt().coerceIn(0, 20)
        val eleSpeed = (p.liftSpeedMmM / 60.0).roundToInt().coerceIn(1, 10)
        val initExp = p.bottomExposureSec.roundToInt().coerceIn(1, 70)
        val pExp = p.normalExposureSec.coerceIn(0.5, 10.0)
        val riseH = p.liftHeightMm.roundToInt().coerceIn(5, 20)

        sendJson(
            JSONObject()
                .put("cmd", "PRINT_PARA_SET")
                .put("bottomExposureNum", botLayers.toString())
                .put("delayLight", lightOff.toString())
                .put("eleSpeed", eleSpeed.toString())
                .put("initExposure", initExp.toString())
                .put("printExposure", String.format(Locale.US, "%.2f", pExp))
                .put("printHeight", riseH.toString())
                .put("token", currentToken())
        )
    }

    fun sendRawJson(raw: String) {
        if (!isConnected() || destroyed.get()) return
        pendingTx.incrementAndGet()
        safeSubmit(txExec) {
            try {
                if (!isConnected()) return@safeSubmit
                listener.onProtocolLog("TX", raw)
                sendWsFrame(0x01, raw.toByteArray(Charsets.UTF_8))
                status = status.copy(txPackets = status.txPackets + 1)
                listener.onStatusUpdated(status, snapshotHistory())
            } catch (e: Exception) {
                listener.onProtocolLog("ERR", "Send failed: ${e.message}")
            } finally {
                pendingTx.decrementAndGet()
            }
        }
    }

    // Zero-copy native chunk upload: streams 64-128 KB chunks straight from C++ g_doc.raw_bytes()
    // so uploading a 100 MB .cxdlpv4 uses <512 KB Java heap instead of causing OutOfMemoryError!
    fun uploadCxdlpv4FromNative(fileName: String, totalBytes: Long, startAfter: Boolean): Boolean {
        if (!isConnected() || destroyed.get() || totalBytes <= 0L) return false
        val gen: Long
        val baseName = fileName.substringAfterLast('/')
        synchronized(uploadLock) {
            if (uploading) return false
            uploading = true
            uploadStartAfter = startAfter
            uploadWaitingStartAck = true
            uploadStreamStarted = false
            uploadPrinterCompress = false
            uploadCodecLocked = false
            uploadWaitingChunkAck = false
            uploadFileName = baseName
            uploadFromNative = true
            uploadTotalSize = totalBytes
            uploadBytes = ByteArray(0)
            uploadOffset = 0L
            gen = ++uploadGen
        }

        listener.onUploadProgress(0L, totalBytes, "Computing MD5 & handshaking $baseName...")
        safeSubmit(txExec) {
            try {
                val md = MessageDigest.getInstance("MD5")
                var off = 0L
                while (off < totalBytes) {
                    if (!isUploadActive(gen) || !isConnected()) return@safeSubmit
                    val take = min(262144L, totalBytes - off).toInt()
                    val chunk = HalotNative.readLoadedChunk(off, take)
                        ?: throw IllegalStateException("Native document unloaded during MD5.")
                    if (chunk.isEmpty()) break
                    md.update(chunk)
                    off += chunk.size.toLong()
                }
                if (!isUploadActive(gen) || !isConnected()) return@safeSubmit
                val digest = md.digest()
                val sb = StringBuilder(32)
                for (b in digest) sb.append(String.format(Locale.US, "%02x", b.toInt() and 0xFF))
                val md5 = sb.toString()

                val tok = currentToken()
                val startObj = JSONObject()
                    .put("cmd", "START_FILE")
                    .put("compress", false)
                    .put("filename", baseName)
                    .put("key", md5)
                    .put("offset", "0")
                    .put("size", totalBytes.toString())
                if (tok.isNotEmpty()) startObj.put("token", tok)

                listener.onUploadProgress(0L, totalBytes, "Handshaking START_FILE for $baseName...")
                sendJsonDirectOnTxThread(startObj)

                uploadAckTask?.cancel(false)
                uploadAckTask = safeSchedule(400L) {
                    val shouldStart = synchronized(uploadLock) {
                        uploading && uploadGen == gen && uploadWaitingStartAck && isConnected()
                    }
                    if (shouldStart) {
                        listener.onProtocolLog("INFO", "No START_FILE ACK in 400ms — starting chunked transfer...")
                        beginNativeTransfer(gen)
                    }
                }
            } catch (e: Exception) {
                cancelUpload()
                if (!destroyed.get()) listener.onUploadFinished(false, "Upload init error: ${e.message}")
            }
        }
        return true
    }

    fun uploadCxdlpv4Bytes(fileName: String, bytes: ByteArray, startAfter: Boolean): Boolean {
        if (!isConnected() || destroyed.get() || bytes.isEmpty()) return false
        val gen: Long
        val baseName = fileName.substringAfterLast('/')
        synchronized(uploadLock) {
            if (uploading) return false
            uploading = true
            uploadStartAfter = startAfter
            uploadWaitingStartAck = true
            uploadStreamStarted = false
            uploadPrinterCompress = false
            uploadCodecLocked = false
            uploadWaitingChunkAck = false
            uploadFileName = baseName
            uploadFromNative = false
            uploadTotalSize = bytes.size.toLong()
            uploadBytes = bytes
            uploadOffset = 0L
            gen = ++uploadGen
        }

        val md5 = md5Hex(bytes)
        val tok = currentToken()
        val startObj = JSONObject()
            .put("cmd", "START_FILE")
            .put("compress", false)
            .put("filename", baseName)
            .put("key", md5)
            .put("offset", "0")
            .put("size", bytes.size.toString())
        if (tok.isNotEmpty()) startObj.put("token", tok)

        listener.onUploadProgress(0L, bytes.size.toLong(), "Handshaking START_FILE for $baseName...")
        sendJson(startObj)

        uploadAckTask?.cancel(false)
        uploadAckTask = safeSchedule(400L) {
            val shouldStart = synchronized(uploadLock) {
                uploading && uploadGen == gen && uploadWaitingStartAck && isConnected()
            }
            if (shouldStart) {
                listener.onProtocolLog("INFO", "No START_FILE ACK in 400ms — starting chunked transfer...")
                beginNativeTransfer(gen)
            }
        }
        return true
    }

    private fun isUploadActive(gen: Long): Boolean = synchronized(uploadLock) {
        uploading && uploadGen == gen
    }

    fun cancelUpload() {
        uploadAckTask?.cancel(false)
        uploadTimeoutTask?.cancel(false)
        synchronized(uploadLock) {
            uploadGen++
            uploading = false
            uploadWaitingStartAck = false
            uploadStreamStarted = false
            uploadWaitingChunkAck = false
            uploadFromNative = false
            uploadTotalSize = 0L
            uploadBytes = ByteArray(0)
            uploadOffset = 0L
            uploadCodecQueue = emptyList()
            uploadCodecIdx = 0
        }
    }

    private fun beginNativeTransfer(gen: Long) {
        val logMsg: String
        synchronized(uploadLock) {
            if (!uploading || uploadGen != gen || !isConnected() || uploadStreamStarted) return
            uploadWaitingStartAck = false
            uploadStreamStarted = true
            uploadCodecLocked = false
            uploadCodecIdx = 0
            uploadCodecQueue = if (uploadPrinterCompress) {
                listOf(UploadCodec.QT_QCOMPRESS, UploadCodec.RAW_ZLIB, UploadCodec.GZIP, UploadCodec.RAW_UNCOMPRESSED)
            } else {
                listOf(UploadCodec.RAW_UNCOMPRESSED, UploadCodec.QT_QCOMPRESS, UploadCodec.RAW_ZLIB, UploadCodec.GZIP)
            }
            logMsg = "START_FILE accepted (compress=$uploadPrinterCompress, offset=$uploadOffset, size=$uploadTotalSize) — starting chunked transfer..."
        }
        listener.onProtocolLog("INFO", logMsg)
        sendNextChunk(gen)
    }

    private fun sendNextChunk(gen: Long) {
        val total: Long
        val off: Long
        val rawLen: Int
        val codec: UploadCodec
        val codecLocked: Boolean
        val fromNative: Boolean
        val rawChunk: ByteArray

        synchronized(uploadLock) {
            if (!uploading || uploadGen != gen || !isConnected()) return
            total = uploadTotalSize
            off = uploadOffset
            if (off >= total) {
                listener.onUploadProgress(total, total, "Sent 100% — waiting for Halot R6 CHECK_DATA...")
                scheduleUploadTimeout(20000L, gen)
                return
            }
            if (uploadCodecIdx !in uploadCodecQueue.indices) {
                cancelUpload()
                listener.onUploadFinished(false, "Upload codec state invalid.")
                return
            }
            val maxChunk = if (uploadCodecLocked) STREAM_CHUNK_BYTES else PROBE_CHUNK_BYTES
            rawLen = min((total - off).toInt(), maxChunk)
            codec = uploadCodecQueue[uploadCodecIdx]
            codecLocked = uploadCodecLocked
            fromNative = uploadFromNative
            rawChunk = if (fromNative) {
                ByteArray(0) // Read lazily on txExec below
            } else {
                val endIdx = off.toInt() + rawLen
                if (off < 0L || endIdx > uploadBytes.size) return
                uploadBytes.copyOfRange(off.toInt(), endIdx)
            }
        }

        safeSubmit(txExec) {
            try {
                if (!isUploadActive(gen) || !isConnected()) return@safeSubmit
                val chunkBytes = if (fromNative) {
                    HalotNative.readLoadedChunk(off, rawLen)
                        ?: throw IllegalStateException("Failed to read native upload chunk @$off")
                } else {
                    rawChunk
                }
                if (chunkBytes.isEmpty()) throw IllegalStateException("Empty upload chunk @$off")

                val payload = when (codec) {
                    UploadCodec.RAW_UNCOMPRESSED -> chunkBytes
                    UploadCodec.QT_QCOMPRESS -> HalotNative.qCompress(chunkBytes, 1)
                    UploadCodec.RAW_ZLIB -> HalotNative.rawZlibCompress(chunkBytes, 1)
                    UploadCodec.GZIP -> HalotNative.gzipCompress(chunkBytes, 1)
                } ?: throw IllegalStateException("Compression failed (${codec.label}) — low memory")

                synchronized(uploadLock) {
                    if (!uploading || uploadGen != gen) return@safeSubmit
                    uploadWaitingChunkAck = true
                }
                if (!codecLocked) {
                    listener.onProtocolLog("TX", "<Probe chunk @$off: ${chunkBytes.size} raw B -> ${payload.size} wire B via ${codec.label}>")
                }
                sendWsFrame(0x02, payload)
                scheduleUploadTimeout(15000L, gen)
            } catch (e: Exception) {
                if (isUploadActive(gen)) {
                    cancelUpload()
                    if (!destroyed.get()) listener.onUploadFinished(false, "Upload send error: ${e.message}")
                }
            }
        }
    }

    private fun scheduleUploadTimeout(ms: Long, gen: Long) {
        uploadTimeoutTask?.cancel(false)
        uploadTimeoutTask = safeSchedule(ms) {
            if (isUploadActive(gen)) {
                cancelUpload()
                listener.onUploadFinished(false, "Timed out waiting for Halot R6 START_DATA / CHECK_DATA.")
            }
        }
    }

    private fun sendJsonDirectOnTxThread(obj: JSONObject) {
        if (!isConnected()) return
        val text = obj.toString()
        if (lastReqSentMs == 0L) lastReqSentMs = System.currentTimeMillis()
        listener.onProtocolLog("TX", text)
        sendWsFrame(0x01, text.toByteArray(Charsets.UTF_8))
        status = status.copy(txPackets = status.txPackets + 1)
        listener.onStatusUpdated(status, snapshotHistory())
    }

    private fun sendJson(obj: JSONObject) {
        if (!isConnected() || destroyed.get()) return
        val text = obj.toString()
        pendingTx.incrementAndGet()
        safeSubmit(txExec) {
            try {
                if (!isConnected()) return@safeSubmit
                if (lastReqSentMs == 0L) lastReqSentMs = System.currentTimeMillis()
                listener.onProtocolLog("TX", text)
                sendWsFrame(0x01, text.toByteArray(Charsets.UTF_8))
                status = status.copy(txPackets = status.txPackets + 1)
                listener.onStatusUpdated(status, snapshotHistory())
            } catch (e: Exception) {
                listener.onProtocolLog("ERR", "TX failed: ${e.message}")
            } finally {
                pendingTx.decrementAndGet()
            }
        }
    }

    private fun sendWsFrame(opcode: Int, payload: ByteArray) {
        val out = outStream ?: throw IllegalStateException("Not connected")
        val len = payload.size.toLong()
        val mask = ByteArray(4)
        rng.nextBytes(mask)

        val hdr = ByteArrayOutputStream(14)
        hdr.write(0x80 or (opcode and 0x0F))
        when {
            len < 126 -> hdr.write(0x80 or len.toInt())
            len <= 0xFFFF -> {
                hdr.write(0x80 or 126)
                hdr.write(((len shr 8) and 0xFF).toInt())
                hdr.write((len and 0xFF).toInt())
            }
            else -> {
                hdr.write(0x80 or 127)
                for (shift in 56 downTo 0 step 8) {
                    hdr.write(((len shr shift) and 0xFF).toInt())
                }
            }
        }
        hdr.write(mask)

        val masked = ByteArray(payload.size)
        for (i in payload.indices) {
            masked[i] = (payload[i].toInt() xor mask[i and 3].toInt()).toByte()
        }

        synchronized(writeLock) {
            out.write(hdr.toByteArray())
            out.write(masked)
            out.flush()
        }
    }

    private fun readLoop(inp: DataInputStream, mySeq: Long) {
        val fragBuf = ByteArrayOutputStream()
        var fragOpcode = 0
        while (connectedFlag.get() && !destroyed.get() && connectSeq.get() == mySeq) {
            val b0 = try {
                inp.read()
            } catch (_: SocketTimeoutException) {
                if (!connectedFlag.get() || destroyed.get() || connectSeq.get() != mySeq) break
                val quietMs = System.currentTimeMillis() - lastRxMs
                if (telemetryEnabled && !backgroundMode && !uploading && quietMs > 30000L) {
                    throw IllegalStateException("Printer stopped responding (30s WiFi timeout).")
                }
                continue
            }
            if (b0 < 0) break
            val b1 = inp.read()
            if (b1 < 0) break
            lastRxMs = System.currentTimeMillis()

            val fin = (b0 and 0x80) != 0
            val opcode = b0 and 0x0F
            val masked = (b1 and 0x80) != 0
            var len = (b1 and 0x7F).toLong()
            if (len == 126L) {
                len = inp.readUnsignedShort().toLong()
            } else if (len == 127L) {
                len = inp.readLong()
            }
            if (len < 0 || len > 32L * 1024L * 1024L) {
                throw IllegalStateException("Oversized WS frame ($len B)")
            }

            val mask = if (masked) ByteArray(4).also { inp.readFully(it) } else null
            val payload = ByteArray(len.toInt())
            if (payload.isNotEmpty()) inp.readFully(payload)
            if (mask != null) {
                for (i in payload.indices) {
                    payload[i] = (payload[i].toInt() xor mask[i and 3].toInt()).toByte()
                }
            }

            when (opcode) {
                0x08 -> {
                    try { sendWsFrame(0x08, ByteArray(0)) } catch (_: Exception) {}
                    break
                }
                0x09 -> {
                    try { sendWsFrame(0x0A, payload.copyOf(min(payload.size, 125))) } catch (_: Exception) {}
                }
                0x0A -> { /* Pong */ }
                0x01, 0x02 -> {
                    if (fin) {
                        handleIncomingBytes(payload)
                    } else {
                        fragOpcode = opcode
                        fragBuf.reset()
                        fragBuf.write(payload)
                    }
                }
                0x00 -> if (fragOpcode != 0) {
                    fragBuf.write(payload)
                    if (fin) {
                        handleIncomingBytes(fragBuf.toByteArray())
                        fragBuf.reset()
                        fragOpcode = 0
                    }
                }
            }
        }
    }

    private fun handleIncomingBytes(raw: ByteArray) {
        val now = System.currentTimeMillis()
        var rtt = status.rttMs
        if (lastReqSentMs > 0L && now >= lastReqSentMs) {
            val d = (now - lastReqSentMs).toDouble()
            if (d < 10000.0) rtt = d
            lastReqSentMs = 0L
        }

        // Strip trailing embedded-firmware NUL bytes
        val clean = String(raw, Charsets.UTF_8).replace("\u0000", "").trim()
        status = status.copy(rxPackets = status.rxPackets + 1, rttMs = rtt, lastRxPreview = clean.take(260))
        listener.onProtocolLog("RX", clean)

        try {
            val json = JSONObject(clean)
            parseTelemetryJson(json)
        } catch (_: Exception) {
            listener.onStatusUpdated(status, snapshotHistory())
        }
    }

    private fun optDoubleFlex(o: JSONObject, key: String): Double? {
        if (!o.has(key) || o.isNull(key)) return null
        val v = o.opt(key) ?: return null
        return when (v) {
            is Number -> v.toDouble()
            is String -> v.trim().toDoubleOrNull()
            else -> null
        }
    }

    private fun optIntFlex(o: JSONObject, key: String): Int? = optDoubleFlex(o, key)?.roundToInt()

    private fun normalizeState(raw: String): String {
        return when (raw.trim().uppercase(Locale.US)) {
            "PRINT_GENERAL", "PRINT_IDLE", "IDLE", "READY", "0", "PRINT_STOP", "PRINT_STOPPING" -> "Idle"
            "PRINT_PROCESSING", "PRINTING", "BUSY", "1" -> "Printing"
            "PRINT_PAUSE", "PRINT_PAUSED", "PAUSE", "PAUSED", "2" -> "Paused"
            "PRINT_COMPLETE", "PRINT_COMPLETING", "COMPLETE", "FINISHED", "3" -> "Finished"
            "TOKEN_ERROR" -> "TOKEN_ERROR"
            else -> raw.trim()
        }
    }

    private fun parseTelemetryJson(root: JSONObject) {
        val cmd = root.optString("cmd", "")

        if (cmd == "START_FILE") {
            val ec = optIntFlex(root, "errorcode") ?: 0
            if (ec != 0) {
                val wsSt = optIntFlex(root, "wifistate")
                cancelUpload()
                val msg = buildString {
                    append("Halot R6 rejected START_FILE (errorcode=$ec")
                    if (wsSt != null) append(", wifistate=$wsSt")
                    append("). Check USB storage / PIN & Idle screen.")
                }
                listener.onUploadFinished(false, msg)
                return
            }
            var startGen: Long? = null
            synchronized(uploadLock) {
                if (uploading && uploadWaitingStartAck) {
                    uploadPrinterCompress = root.optBoolean("compress", false)
                    val off = optDoubleFlex(root, "offset")?.toLong() ?: 0L
                    if (off in 1 until uploadTotalSize) uploadOffset = off
                    startGen = uploadGen
                }
            }
            if (startGen != null) {
                uploadAckTask?.cancel(false)
                beginNativeTransfer(startGen!!)
            }
            return
        }

        if (cmd == "START_DATA") {
            val ec = optIntFlex(root, "errorcode") ?: 0
            if (ec != 0) {
                cancelUpload()
                listener.onUploadFinished(false, "Halot R6 START_DATA error (errorcode=$ec).")
                return
            }
            val rec = optDoubleFlex(root, "received")?.toLong() ?: 0L
            var action = 0 // 0=none, 1=sendNext, 2=waitCheckData, 3=retryCodec, 4=failAll
            var gen = 0L
            var tot = 0L
            var fname = ""
            var logInfo: String? = null

            synchronized(uploadLock) {
                tot = optDoubleFlex(root, "size")?.toLong() ?: uploadTotalSize
                fname = uploadFileName
                gen = uploadGen
                if (uploading && uploadWaitingChunkAck) {
                    uploadWaitingChunkAck = false
                    if (rec > uploadOffset) {
                        if (!uploadCodecLocked && uploadCodecIdx in uploadCodecQueue.indices) {
                            uploadCodecLocked = true
                            logInfo = "Halot R6 accepted '${uploadCodecQueue[uploadCodecIdx].label}' (received=$rec / $tot)!"
                        }
                        uploadOffset = rec
                        action = if (uploadOffset < uploadTotalSize) 1 else 2
                    } else if (!uploadCodecLocked && uploadCodecIdx in uploadCodecQueue.indices) {
                        val prev = uploadCodecQueue[uploadCodecIdx].label
                        uploadCodecIdx++
                        if (uploadCodecIdx < uploadCodecQueue.size) {
                            val next = uploadCodecQueue[uploadCodecIdx].label
                            logInfo = "Printer returned received=$rec with $prev — retrying chunk #0 with $next..."
                            action = 3
                        } else {
                            action = 4
                        }
                    }
                }
            }
            if (logInfo != null) listener.onProtocolLog("INFO", logInfo!!)
            when (action) {
                1 -> {
                    val pct = if (tot > 0) ((rec * 100) / tot).toInt() else 0
                    listener.onUploadProgress(rec, tot, "Halot R6 receiving $fname ($pct%)...")
                    sendNextChunk(gen)
                }
                2 -> {
                    listener.onUploadProgress(tot, tot, "Sent 100% — waiting for CHECK_DATA...")
                    scheduleUploadTimeout(20000L, gen)
                }
                3 -> sendNextChunk(gen)
                4 -> {
                    cancelUpload()
                    listener.onUploadFinished(false, "Halot R6 returned received=0 for all codecs.")
                }
            }
            return
        }

        if (cmd == "CHECK_DATA") {
            // Confirmed on physical Halot R6: checkstate == 1 means verified OK, 0 means failed!
            val cst = optIntFlex(root, "checkstate") ?: 1
            val ok = (cst == 1)
            val autoStart: Boolean
            val doneName: String
            val doneSize: Long
            synchronized(uploadLock) {
                autoStart = uploadStartAfter
                doneName = uploadFileName
                doneSize = uploadTotalSize
            }
            cancelUpload()
            listener.onUploadFinished(
                ok,
                if (ok) "Uploaded & verified $doneName (checkstate=1)"
                else "Halot R6 file verification failed (checkstate=$cst)"
            )
            if (ok) {
                synchronized(remoteFiles) {
                    remoteFiles.removeAll { it.name == doneName }
                    remoteFiles.add(0, PrinterFileEntry(doneName, doneSize))
                    listener.onFilesUpdated(remoteFiles.toList())
                }
                if (autoStart) {
                    safeSchedule(250L) {
                        if (isConnected()) startPrint(doneName)
                    }
                }
            }
            return
        }

        if (cmd == "START_PRINT" || cmd == "PRINT_PAUSE" || cmd == "PRINT_STOP" || cmd == "PRINT_PARA_SET") {
            val stAck = root.optString("status", "")
            if (stAck.equals("TOKEN_ERROR", ignoreCase = true)) {
                status = status.copy(tokenError = true, authenticated = false, state = "TOKEN_ERROR")
                listener.onTokenError("Halot R6 returned TOKEN_ERROR on $cmd — verify your 1-8 char HALOT BOX Password.")
                listener.onStatusUpdated(status, snapshotHistory())
            } else {
                safeSchedule(250L) {
                    if (isConnected() && !uploading) requestStatus()
                }
            }
            return
        }

        var st = status
        val ver = root.optString("version", "")
        if (ver.isNotEmpty()) st = st.copy(firmware = ver)

        val psRaw = root.optString("printStatus", "")
        if (psRaw.isNotEmpty()) {
            val norm = normalizeState(psRaw)
            if (norm == "TOKEN_ERROR") {
                st = st.copy(state = "TOKEN_ERROR", tokenError = true, authenticated = false)
                listener.onTokenError(
                    "Halot R6 returned TOKEN_ERROR! Enter the exact 1-8 character Password from:\n" +
                    "Settings -> Print Settings -> HALOT BOX -> Password"
                )
            } else {
                st = st.copy(state = norm, tokenError = false, authenticated = true)
            }
        }

        val fn = root.optString("filename", "")
        if (fn.isNotEmpty()) st = st.copy(activeFile = fn)
        optIntFlex(root, "curSliceLayer")?.let { st = st.copy(currentLayer = max(0, it)) }
        optIntFlex(root, "sliceLayerCount")?.let { st = st.copy(totalLayers = max(0, it)) }
        if (st.totalLayers > 0) {
            st = st.copy(progressPercent = (100.0 * st.currentLayer) / st.totalLayers)
        }
        optIntFlex(root, "printRemainTime")?.let { st = st.copy(remainingSec = max(0, it)) }
        optDoubleFlex(root, "layerThickness")?.takeIf { it > 0.0 }?.let {
            st = st.copy(layerThicknessMm = it)
            if (st.currentLayer > 0) st = st.copy(zPosMm = st.currentLayer * it, hasZPos = true)
        }
        val resin = root.optString("resin", "")
        if (resin.isNotEmpty()) st = st.copy(resinName = resin)
        optIntFlex(root, "camera")?.let { st = st.copy(cameraState = it) }
        optIntFlex(root, "mode")?.let { st = st.copy(printMode = it) }
        optDoubleFlex(root, "printExposure")?.let { st = st.copy(exposureSec = it, hasPrintParams = true) }
        optDoubleFlex(root, "initExposure")?.let { st = st.copy(bottomExposureSec = it, hasPrintParams = true) }
        optDoubleFlex(root, "delayLight")?.let { st = st.copy(lightOffSec = it, hasPrintParams = true) }
        optDoubleFlex(root, "printHeight")?.let { st = st.copy(liftHeightMm = it, hasPrintParams = true) }
        optDoubleFlex(root, "eleSpeed")?.let {
            val mmMin = if (it <= 15.0) it * 60.0 else it
            st = st.copy(liftSpeedMmM = mmMin, hasPrintParams = true)
        }
        optIntFlex(root, "bottomExposureNum")?.takeIf { it > 0 }?.let {
            st = st.copy(bottomLayers = it, hasPrintParams = true)
        }
        optDoubleFlex(root, "ledTemp")?.let { st = st.copy(ledTempC = it, hasLedTemp = true) }
        optDoubleFlex(root, "zPos")?.let { st = st.copy(zPosMm = it, hasZPos = true) }

        status = st.copy(connected = isConnected())
        val smp = TelemetrySample(
            timestampMs = System.currentTimeMillis(),
            rttMs = max(0.0, status.rttMs),
            progressPercent = status.progressPercent,
            zPosMm = status.zPosMm,
            ledTempC = status.ledTempC,
            hasZPos = status.hasZPos,
            hasLedTemp = status.hasLedTemp
        )
        synchronized(history) {
            history.add(smp)
            if (history.size > 60) history.removeAt(0)
        }
        listener.onStatusUpdated(status, snapshotHistory())
    }

    private fun snapshotHistory(): List<TelemetrySample> = synchronized(history) { history.toList() }
}

// Built-in 100% Offline Loopback Virtual Halot R6 Simulator (127.0.0.1) speaking real qCompress + checkstate=1!
class LocalHalotSimulator(private val onLog: (String) -> Unit) {
    private var server: ServerSocket? = null
    private val running = AtomicBoolean(false)
    @Volatile var listeningPort: Int = 0
        private set

    fun start(port: Int, requiredPin: String): Boolean {
        stop()
        return try {
            val srv = ServerSocket(port, 4, InetAddress.getByName("127.0.0.1"))
            server = srv
            listeningPort = srv.localPort
            running.set(true)
            onLog("Virtual Halot R6 Simulator listening on ws://127.0.0.1:$listeningPort (compress=true)")
            Thread { acceptLoop(srv, requiredPin) }.apply { isDaemon = true; start() }
            true
        } catch (e: Exception) {
            onLog("Simulator start failed: ${e.message}")
            false
        }
    }

    fun stop() {
        running.set(false)
        try { server?.close() } catch (_: Exception) {}
        server = null
        listeningPort = 0
    }

    private fun acceptLoop(srv: ServerSocket, requiredPin: String) {
        val expectedToken = if (requiredPin.isEmpty()) "" else HalotNative.computeHalotDesToken(requiredPin)
        while (running.get()) {
            val client = try { srv.accept() } catch (_: Exception) { break }
            Thread { handleClient(client, expectedToken) }.apply { isDaemon = true; start() }
        }
    }

    private fun handleClient(sock: Socket, expectedToken: String) {
        var printState = "PRINT_GENERAL"
        var activeFile = ""
        var curLayer = 0
        var totalLayers = 0
        var exp = 2.2
        var botExp = 26.0
        var lightOff = 1.0
        var liftH = 6.0
        var eleSpeed = 2
        var botLayers = 4
        var rxExpected = 0L
        var rxReceived = 0L
        var rxKey = ""

        try {
            sock.use { s ->
                val inp = DataInputStream(BufferedInputStream(s.getInputStream()))
                val out = s.getOutputStream()

                // Read WebSocket HTTP handshake
                val hdr = ByteArrayOutputStream()
                var m = 0
                while (hdr.size() < 8192) {
                    val b = inp.read()
                    if (b < 0) return
                    hdr.write(b)
                    m = when {
                        (m == 0 || m == 2) && b == '\r'.code -> m + 1
                        (m == 1 || m == 3) && b == '\n'.code -> m + 1
                        b == '\r'.code -> 1
                        else -> 0
                    }
                    if (m == 4) break
                }
                var wsKey = ""
                for (line in hdr.toString("US-ASCII").split("\r\n")) {
                    val c = line.indexOf(':')
                    if (c > 0 && line.substring(0, c).trim().equals("Sec-WebSocket-Key", true)) {
                        wsKey = line.substring(c + 1).trim()
                    }
                }
                val acc = Base64.encodeToString(
                    MessageDigest.getInstance("SHA-1")
                        .digest((wsKey + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").toByteArray(Charsets.US_ASCII)),
                    Base64.NO_WRAP
                )
                out.write(
                    ("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n" +
                     "Sec-WebSocket-Accept: $acc\r\n\r\n").toByteArray(Charsets.US_ASCII)
                )
                out.flush()

                fun sendText(json: JSONObject) {
                    val p = json.toString().toByteArray(Charsets.UTF_8)
                    val f = ByteArrayOutputStream(p.size + 10)
                    f.write(0x81)
                    when {
                        p.size < 126 -> f.write(p.size)
                        p.size <= 0xFFFF -> { f.write(126); f.write(p.size shr 8); f.write(p.size and 0xFF) }
                        else -> {
                            f.write(127)
                            val l = p.size.toLong()
                            for (sh in 56 downTo 0 step 8) f.write(((l shr sh) and 0xFF).toInt())
                        }
                    }
                    f.write(p)
                    out.write(f.toByteArray())
                    out.flush()
                }

                while (running.get()) {
                    val b0 = inp.read()
                    if (b0 < 0) break
                    val b1 = inp.read()
                    if (b1 < 0) break
                    val op = b0 and 0x0F
                    val masked = (b1 and 0x80) != 0
                    var len = (b1 and 0x7F).toLong()
                    if (len == 126L) len = inp.readUnsignedShort().toLong()
                    else if (len == 127L) len = inp.readLong()
                    val mask = if (masked) ByteArray(4).also { inp.readFully(it) } else null
                    val payload = ByteArray(len.toInt())
                    if (payload.isNotEmpty()) inp.readFully(payload)
                    if (mask != null) {
                        for (i in payload.indices) payload[i] = (payload[i].toInt() xor mask[i and 3].toInt()).toByte()
                    }
                    if (op == 0x08) break
                    if (op == 0x01) {
                        val req = JSONObject(String(payload, Charsets.UTF_8))
                        val cmd = req.optString("cmd", "")
                        if (cmd == "VERSION_CHECK") {
                            sendText(JSONObject().put("cmd", "VERSION_CHECK").put("version", "v2.2.15-ANDROID-SIM"))
                            continue
                        }
                        if (expectedToken.isNotEmpty() && req.optString("token", "") != expectedToken) {
                            sendText(JSONObject().put("cmd", cmd).put("printStatus", "TOKEN_ERROR"))
                            continue
                        }
                        when (cmd) {
                            "GET_PRINT_STATUS" -> {
                                if (printState == "PRINT_PROCESSING" && curLayer < totalLayers) {
                                    curLayer++
                                    if (curLayer >= totalLayers) printState = "PRINT_COMPLETE"
                                }
                                val isBusy = printState == "PRINT_PROCESSING" || printState == "PRINT_PAUSE"
                                sendText(
                                    JSONObject()
                                        .put("cmd", "GET_PRINT_STATUS")
                                        .put("printStatus", printState)
                                        .put("camera", "1")
                                        .put("mode", "0")
                                        .put("filename", if (isBusy) activeFile else "")
                                        .put("curSliceLayer", if (isBusy) curLayer.toString() else "")
                                        .put("sliceLayerCount", if (isBusy) totalLayers.toString() else "")
                                        .put("printRemainTime", if (isBusy) ((totalLayers - curLayer) * 7).toString() else "")
                                        .put("printExposure", if (isBusy) exp.toString() else "")
                                        .put("initExposure", if (isBusy) botExp.toString() else "")
                                        .put("delayLight", if (isBusy) lightOff.toString() else "")
                                        .put("printHeight", if (isBusy) liftH.toString() else "")
                                        .put("eleSpeed", if (isBusy) eleSpeed.toString() else "")
                                        .put("bottomExposureNum", if (isBusy) botLayers.toString() else "")
                                        .put("layerThickness", if (isBusy) "0.05" else "")
                                        .put("resin", if (isBusy) "Standard Grey" else "")
                                )
                            }
                            "START_FILE" -> {
                                rxKey = req.optString("key", "")
                                rxExpected = req.optString("size", "0").toLongOrNull() ?: 0L
                                rxReceived = 0L
                                activeFile = req.optString("filename", "upload.cxdlpv4")
                                sendText(
                                    JSONObject()
                                        .put("cmd", "START_FILE")
                                        .put("compress", true)
                                        .put("errorcode", 0)
                                        .put("filename", activeFile)
                                        .put("key", rxKey)
                                        .put("offset", "0")
                                        .put("size", rxExpected.toString())
                                )
                            }
                            "START_PRINT" -> {
                                activeFile = req.optString("filename", activeFile)
                                printState = "PRINT_PROCESSING"
                                curLayer = 1
                                totalLayers = 60
                                sendText(JSONObject().put("cmd", "START_PRINT").put("status", "OK").put("filename", activeFile))
                            }
                            "PRINT_PAUSE" -> {
                                printState = if (printState == "PRINT_PROCESSING") "PRINT_PAUSE" else "PRINT_PROCESSING"
                                sendText(JSONObject().put("cmd", "PRINT_PAUSE").put("status", "OK"))
                            }
                            "PRINT_STOP" -> {
                                printState = "PRINT_GENERAL"
                                curLayer = 0
                                sendText(JSONObject().put("cmd", "PRINT_STOP").put("status", "OK"))
                            }
                            "PRINT_PARA_SET" -> {
                                req.optString("printExposure", "").toDoubleOrNull()?.let { exp = it }
                                req.optString("initExposure", "").toDoubleOrNull()?.let { botExp = it }
                                req.optString("delayLight", "").toDoubleOrNull()?.let { lightOff = it }
                                req.optString("printHeight", "").toDoubleOrNull()?.let { liftH = it }
                                req.optString("eleSpeed", "").toIntOrNull()?.let { eleSpeed = it }
                                req.optString("bottomExposureNum", "").toIntOrNull()?.let { botLayers = it }
                                sendText(JSONObject().put("cmd", "PRINT_PARA_SET").put("status", "OK"))
                            }
                        }
                    } else if (op == 0x02 && rxExpected > 0L) {
                        val dec = HalotNative.qUncompress(payload) ?: ByteArray(0)
                        rxReceived += dec.size.toLong()
                        sendText(
                            JSONObject()
                                .put("cmd", "START_DATA")
                                .put("errorcode", 0)
                                .put("key", rxKey)
                                .put("received", rxReceived.toString())
                                .put("size", rxExpected.toString())
                        )
                        if (rxReceived >= rxExpected) {
                            rxExpected = 0L
                            sendText(JSONObject().put("cmd", "CHECK_DATA").put("key", rxKey).put("checkstate", 1))
                        }
                    }
                }
            }
        } catch (_: Exception) {}
    }
}
