package com.sandyr6.halotcompanion

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.graphics.Bitmap
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.provider.OpenableColumns
import android.text.InputType
import android.view.Gravity
import android.view.View
import android.widget.Button
import android.widget.CheckBox
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.ScrollView
import android.widget.SeekBar
import android.widget.TextView
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import org.json.JSONObject
import java.io.File
import java.io.PrintWriter
import java.io.StringWriter
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.Executors
import java.util.concurrent.RejectedExecutionException
import java.util.concurrent.atomic.AtomicInteger
import kotlin.math.max

class MainActivity : AppCompatActivity(), HalotWifiListener {

    private val mainHandler = Handler(Looper.getMainLooper())
    private val bgExec = Executors.newSingleThreadExecutor()
    private val timeFmt = SimpleDateFormat("HH:mm:ss", Locale.US)

    private lateinit var wifi: HalotWifiEngine
    private lateinit var simulator: LocalHalotSimulator
    private var simRunning = false

    // Navigation tabs
    private val tabButtons = ArrayList<Button>()
    private val tabPages = ArrayList<View>()
    private var currentTab = 0

    // Tab 1: Connection & Live Telemetry
    private lateinit var strictLanCb: CheckBox
    private lateinit var scanBtn: Button
    private lateinit var ipEdit: EditText
    private lateinit var portEdit: EditText
    private lateinit var pinEdit: EditText
    private lateinit var connectBtn: Button
    private lateinit var simBtn: Button
    private lateinit var stateBadge: TextView
    private lateinit var tokenErrorBanner: TextView
    private lateinit var linkBadge: TextView
    private lateinit var hudRemainingVal: TextView
    private lateinit var hudRemainingSub: TextView
    private lateinit var hudLayerVal: TextView
    private lateinit var hudLayerSub: TextView
    private lateinit var hudElapsedVal: TextView
    private lateinit var hudElapsedSub: TextView
    private lateinit var liveThumbView: ImageView
    private lateinit var liveSliceView: ImageView
    private lateinit var livePreviewCaption: TextView
    private lateinit var btnLoadMatching: Button
    private lateinit var printProgBar: ProgressBar
    private lateinit var printProgText: TextView
    private lateinit var sparklineView: TelemetrySparklineView
    private lateinit var telemetryText: TextView
    private var elapsedAccumMs: Long = 0L
    private var elapsedTotalRefSec: Int = 0
    private var lastPrintingRemainSec: Int = 0
    private var hasPrintingRemainRef: Boolean = false
    private var elapsedSegStartMs: Long = -1L
    private var elapsedRunning: Boolean = false
    private var elapsedStateTag: String = "IDLE"
    private var elapsedJobKey: String = ""
    private var docPrintTimeSec: Int = 0
    private var lastPrinterStatus: HalotPrinterStatus = HalotPrinterStatus()
    private var docThumbBmp: Bitmap? = null
    private var lastLivePreviewFile: String = ""
    private var lastLivePreviewLayer: Int = -1
    private lateinit var liveExpEdit: EditText
    private lateinit var liveBotExpEdit: EditText
    private lateinit var liveBotLayersEdit: EditText
    private lateinit var liveLightOffEdit: EditText
    private lateinit var liveLiftHEdit: EditText
    private lateinit var liveLiftSpdEdit: EditText
    private lateinit var btnLiveRead: Button
    private lateinit var btnLivePush: Button
    private lateinit var btnPause: Button
    private lateinit var btnStop: Button
    private lateinit var btnRefresh: Button
    private var liveParamsSyncedOnce = false
    private val discoveredList = ArrayList<DiscoveredPrinter>()

    // Tab 2: .cxdlpv4 Viewer, Peak Peel, Patcher & Upload
    private lateinit var docTitleText: TextView
    private lateinit var crcBadge: TextView
    private lateinit var thumbView: ImageView
    private lateinit var docMetaText: TextView
    private lateinit var layerView: ImageView
    private lateinit var layerSeek: SeekBar
    private lateinit var layerInfoText: TextView
    private lateinit var playBtn: Button
    private lateinit var peakBtn: Button
    private lateinit var patchExpEdit: EditText
    private lateinit var patchBotExpEdit: EditText
    private lateinit var patchLightOffEdit: EditText
    private lateinit var patchLiftHEdit: EditText
    private lateinit var patchLiftSpdEdit: EditText
    private lateinit var patchRetSpdEdit: EditText
    private lateinit var savePatchBtn: Button
    private lateinit var sendBtn: Button
    private lateinit var sendPrintBtn: Button
    private lateinit var cancelUploadBtn: Button
    private lateinit var uploadBar: ProgressBar
    private lateinit var uploadStatusText: TextView
    private var docLoaded = false
    private var docFileName = ""
    private var docLayerCount = 0
    private var playingLayers = false
    private var pendingPatchedFile: File? = null
    private val pendingDocLayerIdx = AtomicInteger(-1)
    private val pendingLiveLayerIdx = AtomicInteger(-1)

    // Tab 3: Printer Files
    private lateinit var filesContainer: LinearLayout

    // Tab 4: WiFi JSON Log
    private lateinit var logScroll: ScrollView
    private lateinit var logText: TextView
    private lateinit var rawJsonEdit: EditText
    private val logLines = ArrayDeque<String>(250)
    private var logDirty = false

    private fun isUiAlive(): Boolean = !isFinishing && !isDestroyed

    private fun postUi(block: () -> Unit) {
        mainHandler.post {
            if (!isUiAlive()) return@post
            try {
                block()
            } catch (t: Throwable) {
                recordCrashTrace("UI-RECOVERED", t)
            }
        }
    }

    private fun safeBg(tag: String, block: () -> Unit) {
        if (isDestroyed || bgExec.isShutdown) return
        try {
            bgExec.execute {
                try {
                    if (!isDestroyed) block()
                } catch (t: Throwable) {
                    recordCrashTrace(tag, t)
                    postUi { toast("$tag error: ${t.message ?: t.javaClass.simpleName}") }
                }
            }
        } catch (_: RejectedExecutionException) {}
    }

    private fun recordCrashTrace(tag: String, t: Throwable) {
        try {
            val sw = StringWriter()
            t.printStackTrace(PrintWriter(sw))
            val stamp = SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US).format(Date())
            File(filesDir, "last_crash.txt").writeText("[$stamp] [$tag]\n$sw")
        } catch (_: Throwable) {}
    }

    private val playRunnable = object : Runnable {
        override fun run() {
            if (!isUiAlive() || !playingLayers || !docLoaded || docLayerCount <= 0) return
            val next = (layerSeek.progress + 1) % docLayerCount
            layerSeek.progress = next
            mainHandler.postDelayed(this, 140L)
        }
    }

    private val elapsedTickRunnable = object : Runnable {
        override fun run() {
            if (!isUiAlive() || !elapsedRunning) return
            refreshElapsedHud()
            mainHandler.postDelayed(this, 1000L)
        }
    }

    private val openDocLauncher = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri != null) loadCxdlpv4FromUri(uri)
    }

    private val createPatchLauncher = registerForActivityResult(ActivityResultContracts.CreateDocument("application/octet-stream")) { uri: Uri? ->
        val staged = pendingPatchedFile
        pendingPatchedFile = null
        if (uri != null && staged != null && staged.exists()) {
            safeBg("SAVE-PATCH") {
                try {
                    var total = 0L
                    contentResolver.openOutputStream(uri)?.use { out ->
                        staged.inputStream().use { inp ->
                            val buf = ByteArray(65536)
                            while (true) {
                                val r = inp.read(buf)
                                if (r <= 0) break
                                out.write(buf, 0, r)
                                total += r.toLong()
                            }
                            out.flush()
                        }
                    } ?: throw IllegalStateException("Cannot open destination output stream.")
                    postUi {
                        toast("Saved patched .cxdlpv4 (${formatBytes(total)}) with fresh CRC-32!")
                    }
                } finally {
                    try { staged.delete() } catch (_: Exception) {}
                }
            }
        } else {
            try { staged?.delete() } catch (_: Exception) {}
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        // Capture any uncaught crash trace to filesDir/last_crash.txt so it is inspectable on next launch
        val prevHandler = Thread.getDefaultUncaughtExceptionHandler()
        Thread.setDefaultUncaughtExceptionHandler { thread, throwable ->
            recordCrashTrace("FATAL/${thread.name}", throwable)
            prevHandler?.uncaughtException(thread, throwable)
        }

        wifi = HalotWifiEngine(this)
        simulator = LocalHalotSimulator { msg -> onProtocolLog("SIM", msg) }

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.parseColor("#14181F"))
            setPadding(dp(10), dp(10), dp(10), dp(8))
        }

        // Top App Banner + ARM64 NEON Badge
        val header = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, 0, 0, dp(6))
        }
        val titleCol = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        titleCol.addView(TextView(this).apply {
            text = "SandyR6 Companion v0.7-hotfix"
            textSize = 18f
            setTypeface(null, Typeface.BOLD)
            setTextColor(Color.parseColor("#E6EDF7"))
        })
        titleCol.addView(TextView(this).apply {
            text = HalotNative.hardwareSimdInfo()
            textSize = 10.5f
            setTextColor(Color.parseColor("#8FA9C7"))
        })
        header.addView(titleCol, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        header.addView(makeBadge("100% OFFLINE LAN", "#1E5631", "#B9F6CA"))
        root.addView(header)

        // 4 Navigation Tabs
        val tabRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            setPadding(0, 0, 0, dp(6))
        }
        val tabTitles = listOf("Printer", ".cxdlpv4", "Files", "WiFi Log")
        tabTitles.forEachIndexed { idx, label ->
            val btn = Button(this).apply {
                text = label
                isAllCaps = false
                textSize = 12.5f
                setPadding(dp(4), dp(6), dp(4), dp(6))
                setOnClickListener { selectTab(idx) }
            }
            tabButtons.add(btn)
            val lp = LinearLayout.LayoutParams(0, dp(40), 1f).apply {
                setMargins(dp(2), 0, dp(2), 0)
            }
            tabRow.addView(btn, lp)
        }
        root.addView(tabRow)

        val contentFrame = FrameLayout(this)
        val pagePrinter = buildPrinterTab()
        val pageDoc = buildDocumentTab()
        val pageFiles = buildFilesTab()
        val pageLog = buildLogTab()
        tabPages.addAll(listOf(pagePrinter, pageDoc, pageFiles, pageLog))
        for (p in tabPages) contentFrame.addView(p)
        root.addView(contentFrame, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f))

        setContentView(root)
        loadPrefs()
        selectTab(0)
        updateControlStates(false)

        if (HalotNative.verifyDesKat()) {
            onProtocolLog("INFO", "ARM64 NEON core ready (${HalotNative.hardwareSimdInfo()}); NIST FIPS 46-3 DES KAT PASS.")
        }

        // Surface any previous crash report inside WiFi Log for easy diagnosis
        try {
            val crashFile = File(filesDir, "last_crash.txt")
            if (crashFile.exists()) {
                val txt = crashFile.readText().take(1800).trim()
                if (txt.isNotEmpty()) {
                    onProtocolLog("LAST_CRASH", txt)
                    toast("Recovered previous crash log in WiFi Log tab.")
                }
                crashFile.delete()
            }
        } catch (_: Exception) {}
    }

    override fun onStart() {
        super.onStart()
        wifi.setBackgroundMode(false)
        if (elapsedRunning) {
            mainHandler.removeCallbacks(elapsedTickRunnable)
            mainHandler.postDelayed(elapsedTickRunnable, 1000L)
        }
    }

    override fun onStop() {
        if (playingLayers) {
            playingLayers = false
            mainHandler.removeCallbacks(playRunnable)
            playBtn.text = "Play Layers"
        }
        mainHandler.removeCallbacks(elapsedTickRunnable)
        wifi.setBackgroundMode(true)
        super.onStop()
    }

    override fun onDestroy() {
        playingLayers = false
        elapsedRunning = false
        mainHandler.removeCallbacksAndMessages(null)
        wifi.shutdown()
        simulator.stop()
        try { pendingPatchedFile?.delete() } catch (_: Exception) {}
        pendingPatchedFile = null
        bgExec.shutdownNow()
        super.onDestroy()
    }

    // --- UI Builders ---

    private fun buildPrinterTab(): View {
        val scroll = ScrollView(this)
        val col = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(0, dp(2), 0, dp(16))
        }

        // Connection Card
        val connCard = makeCard("Local WiFi Connection (ws://<LAN-IP>:18188)")
        val rowTop = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        strictLanCb = CheckBox(this).apply {
            text = "Strict LAN-Only"
            isChecked = true
            setTextColor(Color.parseColor("#DDE4EF"))
            textSize = 12f
            setOnCheckedChangeListener { _, on -> wifi.strictLanOnly = on }
        }
        scanBtn = makeBtn("Scan WiFi", "#2C5B7C") { startWifiScan() }
        simBtn = makeBtn("Virtual Sim", "#5C4B7A") { toggleSimulator() }
        rowTop.addView(strictLanCb, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        rowTop.addView(scanBtn, lpWrap(dp(4)))
        rowTop.addView(simBtn, lpWrap(dp(4)))
        connCard.addView(rowTop)

        val rowIp = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            setPadding(0, dp(6), 0, 0)
        }
        ipEdit = makeEdit("192.168.1.100", "Halot R6 IP (192.168.x.x)", InputType.TYPE_CLASS_TEXT)
        portEdit = makeEdit("18188", "Port", InputType.TYPE_CLASS_NUMBER)
        rowIp.addView(ipEdit, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 2.2f))
        rowIp.addView(portEdit, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply { leftMargin = dp(6) })
        connCard.addView(rowIp)

        val rowPin = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            setPadding(0, dp(6), 0, 0)
        }
        pinEdit = makeEdit("", "HALOT BOX Password (1-8 chars)", InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD)
        connectBtn = makeBtn("Connect", "#2B7A4B") { toggleConnect() }
        rowPin.addView(pinEdit, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.8f))
        rowPin.addView(connectBtn, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply { leftMargin = dp(6) })
        connCard.addView(rowPin)
        col.addView(connCard)

        // State & Token Error Banner
        stateBadge = TextView(this).apply {
            text = "DISCONNECTED"
            textSize = 14f
            setTypeface(null, Typeface.BOLD)
            gravity = Gravity.CENTER
            setPadding(dp(10), dp(10), dp(10), dp(10))
            background = roundBg("#2C3340")
            setTextColor(Color.parseColor("#DDE4EF"))
        }
        col.addView(stateBadge, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply {
            topMargin = dp(8)
        })

        tokenErrorBanner = TextView(this).apply {
            visibility = View.GONE
            textSize = 12f
            setTypeface(null, Typeface.BOLD)
            setPadding(dp(10), dp(8), dp(10), dp(8))
            background = roundBg("#6B1D1D", "#E55353")
            setTextColor(Color.parseColor("#FFD6D6"))
        }
        col.addView(tokenErrorBanner, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply {
            topMargin = dp(6)
        })

        // Live Telemetry Card
        val telCard = makeCard("Live Bidirectional Telemetry (No Upload Needed)")
        val pollRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, 0, 0, dp(6))
        }
        val liveCb = CheckBox(this).apply {
            text = "Live"
            isChecked = true
            textSize = 11.5f
            setTextColor(Color.parseColor("#DDE4EF"))
            setOnCheckedChangeListener { _, checked ->
                wifi.updateTelemetryRate(wifi.telemetryIntervalMs, checked)
            }
        }
        pollRow.addView(liveCb, lpWrap())
        val rateSpecs = listOf("1.0s" to 1000L, "2.0s" to 2000L, "2.5s" to 2500L, "5.0s" to 5000L)
        val rateBtns = ArrayList<Button>()
        fun styleRateButtons(activeMs: Long) {
            for (i in rateSpecs.indices) {
                val sel = (rateSpecs[i].second == activeMs)
                rateBtns[i].background = roundBg(if (sel) "#2F5D8C" else "#202834", if (sel) "#66B2FF" else "#334155")
                rateBtns[i].setTextColor(Color.parseColor(if (sel) "#FFFFFF" else "#B5C2D6"))
            }
        }
        for ((label, ms) in rateSpecs) {
            val b = Button(this).apply {
                text = label
                isAllCaps = false
                textSize = 11f
                minHeight = 0
                minimumHeight = 0
                minWidth = 0
                minimumWidth = 0
                setPadding(dp(8), dp(4), dp(8), dp(4))
                setOnClickListener {
                    wifi.updateTelemetryRate(ms, liveCb.isChecked)
                    styleRateButtons(ms)
                }
            }
            rateBtns.add(b)
            pollRow.addView(b, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply { leftMargin = dp(4) })
        }
        styleRateButtons(2500L)
        telCard.addView(pollRow)

        linkBadge = TextView(this).apply {
            text = "Link: OFFLINE | TX: 0  RX: 0 | RTT: -- ms"
            textSize = 11.5f
            setTypeface(null, Typeface.BOLD)
            setPadding(dp(8), dp(6), dp(8), dp(6))
            background = roundBg("#171D26")
            setTextColor(Color.parseColor("#9EC4F0"))
        }
        telCard.addView(linkBadge)

        // Highlighted Hero Print HUD: Remaining Time, Current Layer & Pause-Synced Elapsed Timer
        fun makeHudTile(title: String, valColor: String, borderColor: String, initVal: String, initSub: String): Triple<LinearLayout, TextView, TextView> {
            val box = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                gravity = Gravity.CENTER_HORIZONTAL
                background = roundBg("#10151D", borderColor)
                setPadding(dp(6), dp(6), dp(6), dp(6))
            }
            box.addView(TextView(this).apply {
                text = title
                textSize = 9.5f
                setTypeface(null, Typeface.BOLD)
                setTextColor(Color.parseColor("#8FA4BD"))
                gravity = Gravity.CENTER
            })
            val vTxt = TextView(this).apply {
                text = initVal
                textSize = 17f
                setTypeface(null, Typeface.BOLD)
                setTextColor(Color.parseColor(valColor))
                gravity = Gravity.CENTER
            }
            val sTxt = TextView(this).apply {
                text = initSub
                textSize = 9.5f
                setTextColor(Color.parseColor("#9BB0C9"))
                gravity = Gravity.CENTER
                maxLines = 1
            }
            box.addView(vTxt)
            box.addView(sTxt)
            return Triple(box, vTxt, sTxt)
        }

        val hudRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            setPadding(0, dp(6), 0, 0)
        }
        val (remBox, remVal, remSub) = makeHudTile("REMAINING", "#66D9EF", "#2B5266", "--:--:--", "Idle")
        val (layBox, layVal, laySub) = makeHudTile("LAYER", "#8EF0B4", "#265C3F", "0 / 0", "0.0%")
        val (elaBox, elaVal, elaSub) = makeHudTile("ELAPSED", "#FFD180", "#664D24", "00:00:00", "IDLE")
        hudRemainingVal = remVal; hudRemainingSub = remSub
        hudLayerVal = layVal; hudLayerSub = laySub
        hudElapsedVal = elaVal; hudElapsedSub = elaSub
        hudRow.addView(remBox, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        hudRow.addView(layBox, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply { leftMargin = dp(5) })
        hudRow.addView(elaBox, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply { leftMargin = dp(5) })
        telCard.addView(hudRow)

        printProgBar = ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal).apply {
            max = 1000
            progress = 0
        }
        printProgText = TextView(this).apply {
            text = "0.0% (Layer 0 / 0)"
            textSize = 11.5f
            setTextColor(Color.parseColor("#B5C2D6"))
            gravity = Gravity.END
        }
        telCard.addView(printProgBar, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(16)).apply { topMargin = dp(6) })
        telCard.addView(printProgText)

        // Live Print Preview Strip: Model Miniature + Currently Printing UV Layer Slice
        val prevBox = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            background = roundBg("#10151D", "#2B3545")
            setPadding(dp(8), dp(6), dp(8), dp(8))
        }
        val prevImgsRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
        }
        fun makePrevPane(label: String): Pair<LinearLayout, ImageView> {
            val pane = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                gravity = Gravity.CENTER_HORIZONTAL
            }
            pane.addView(TextView(this).apply {
                text = label
                textSize = 11f
                setTypeface(null, Typeface.BOLD)
                setTextColor(Color.parseColor("#9EC4F0"))
                setPadding(0, 0, 0, dp(4))
            })
            val iv = ImageView(this).apply {
                setBackgroundColor(Color.parseColor("#080B10"))
                scaleType = ImageView.ScaleType.FIT_CENTER
                setPadding(dp(2), dp(2), dp(2), dp(2))
            }
            pane.addView(iv, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(176)))
            return pane to iv
        }
        val (thumbPane, thumbIv) = makePrevPane("3D Model Miniature")
        val (slicePane, sliceIv) = makePrevPane("Current Layer Slice")
        liveThumbView = thumbIv
        liveSliceView = sliceIv
        prevImgsRow.addView(thumbPane, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        prevImgsRow.addView(slicePane, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply { leftMargin = dp(8) })
        prevBox.addView(prevImgsRow)

        livePreviewCaption = TextView(this).apply {
            text = "Open or upload the .cxdlpv4 being printed to see its 3D miniature and real-time UV layer slice.\n(Halot R6 :18188 does not stream thumbnails back from printer flash.)"
            textSize = 10.5f
            setTextColor(Color.parseColor("#B5C6DC"))
            setPadding(0, dp(6), 0, dp(4))
        }
        btnLoadMatching = makeBtn("Open Matching .cxdlpv4...", "#2C6AA0") {
            openDocLauncher.launch(arrayOf("*/*"))
        }
        prevBox.addView(livePreviewCaption)
        prevBox.addView(btnLoadMatching, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT))
        telCard.addView(prevBox, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply { topMargin = dp(6) })

        sparklineView = TelemetrySparklineView(this)
        telCard.addView(sparklineView, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(96)).apply { topMargin = dp(6) })

        telemetryText = TextView(this).apply {
            text = "Not connected.\nEnter your Halot R6 local WiFi IP + 1-8 char HALOT BOX Password (or tap Virtual Sim)."
            textSize = 11.5f
            setTextColor(Color.parseColor("#CDE2F7"))
            setPadding(dp(8), dp(8), dp(8), dp(8))
            background = roundBg("#10141B")
        }
        telCard.addView(telemetryText, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply { topMargin = dp(6) })
        col.addView(telCard)

        // Job Controls
        val jobCard = makeCard("Active Print Job Control")
        val jobRow = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL }
        btnPause = makeBtn("Pause / Resume", "#6B4B18") { wifi.pauseOrResumePrint() }
        btnStop = makeBtn("Stop Print", "#8A2C2C") {
            AlertDialog.Builder(this)
                .setTitle("Stop Active Print")
                .setMessage("Cancel the active print job on your Creality Halot R6?")
                .setPositiveButton("Stop") { _, _ -> wifi.stopPrint() }
                .setNegativeButton("Cancel", null)
                .show()
        }
        btnRefresh = makeBtn("Sync Now", "#2F5D8C") { wifi.requestStatus() }
        jobRow.addView(btnPause, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.2f))
        jobRow.addView(btnStop, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply { leftMargin = dp(6) })
        jobRow.addView(btnRefresh, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply { leftMargin = dp(6) })
        jobCard.addView(jobRow)
        col.addView(jobCard)

        // Live Parameter Sync (PRINT_PARA_SET)
        val lpCard = makeCard("Live Print Parameter Sync (PRINT_PARA_SET)")
        liveExpEdit = makeEdit("2.2", "Normal Exp (s)", InputType.TYPE_CLASS_NUMBER or InputType.TYPE_NUMBER_FLAG_DECIMAL)
        liveBotExpEdit = makeEdit("26", "Bottom Exp (s)", InputType.TYPE_CLASS_NUMBER or InputType.TYPE_NUMBER_FLAG_DECIMAL)
        liveBotLayersEdit = makeEdit("4", "Bottom Layers", InputType.TYPE_CLASS_NUMBER)
        liveLightOffEdit = makeEdit("1", "Light-Off (s)", InputType.TYPE_CLASS_NUMBER or InputType.TYPE_NUMBER_FLAG_DECIMAL)
        liveLiftHEdit = makeEdit("8", "Lift Height (mm)", InputType.TYPE_CLASS_NUMBER or InputType.TYPE_NUMBER_FLAG_DECIMAL)
        liveLiftSpdEdit = makeEdit("120", "Lift Speed (mm/m)", InputType.TYPE_CLASS_NUMBER or InputType.TYPE_NUMBER_FLAG_DECIMAL)

        lpCard.addView(makeFieldPair("Normal Exp (s):", liveExpEdit, "Bottom Exp (s):", liveBotExpEdit))
        lpCard.addView(makeFieldPair("Bottom Layers:", liveBotLayersEdit, "Light-Off (s):", liveLightOffEdit))
        lpCard.addView(makeFieldPair("Lift Height (mm):", liveLiftHEdit, "Lift Speed (mm/m):", liveLiftSpdEdit))

        val lpBtnRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            setPadding(0, dp(6), 0, 0)
        }
        btnLiveRead = makeBtn("Read Printer", "#293240") { syncLiveParamsFromPrinter() }
        btnLivePush = makeBtn("Push Live to Halot R6", "#2F5D8C") { pushLiveParams() }
        lpBtnRow.addView(btnLiveRead, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        lpBtnRow.addView(btnLivePush, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.3f).apply { leftMargin = dp(6) })
        lpCard.addView(lpBtnRow)
        col.addView(lpCard)

        scroll.addView(col)
        return scroll
    }

    private fun buildDocumentTab(): View {
        val scroll = ScrollView(this)
        val col = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(0, dp(2), 0, dp(16))
        }

        val topCard = makeCard(".cxdlpv4 File Opener & Hardware CRC-32 Inspector")
        val openRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val btnOpen = makeBtn("Open .cxdlpv4...", "#2C6AA0") { openDocLauncher.launch(arrayOf("*/*")) }
        crcBadge = makeBadge("NO FILE", "#2C3340", "#DDE4EF")
        openRow.addView(btnOpen, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        openRow.addView(crcBadge, lpWrap(dp(6)))
        topCard.addView(openRow)

        docTitleText = TextView(this).apply {
            text = "No .cxdlpv4 loaded"
            textSize = 13f
            setTypeface(null, Typeface.BOLD)
            setTextColor(Color.parseColor("#CFE2FA"))
            setPadding(0, dp(6), 0, dp(4))
        }
        topCard.addView(docTitleText)

        val metaRow = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL }
        thumbView = ImageView(this).apply {
            setBackgroundColor(Color.parseColor("#0D1015"))
            scaleType = ImageView.ScaleType.FIT_CENTER
        }
        docMetaText = TextView(this).apply {
            text = "Open any Creality Halot R6 .cxdlpv4 file to inspect layers with ARM NEON, verify hardware CRC-32/IEEE0, scan peak FEP peel area, patch exposures offline, or send directly over WiFi."
            textSize = 11.5f
            setTextColor(Color.parseColor("#BFD2E8"))
            setPadding(dp(8), 0, 0, 0)
        }
        metaRow.addView(thumbView, LinearLayout.LayoutParams(dp(96), dp(96)))
        metaRow.addView(docMetaText, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        topCard.addView(metaRow)
        col.addView(topCard)

        // ARM NEON UV Layer Scrubber Card
        val layerCard = makeCard("ARM NEON UV Layer Mask Inspector (1620 x 2560)")
        layerView = ImageView(this).apply {
            setBackgroundColor(Color.parseColor("#080A10"))
            scaleType = ImageView.ScaleType.FIT_CENTER
        }
        layerCard.addView(layerView, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(240)))

        layerSeek = SeekBar(this).apply {
            isEnabled = false
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, progress: Int, fromUser: Boolean) {
                    if (docLoaded) renderLayerAsync(progress)
                }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }
        layerCard.addView(layerSeek, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply { topMargin = dp(6) })

        val scrubBtns = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL }
        playBtn = makeBtn("Play Layers", "#293240") { togglePlayLayers() }.apply { isEnabled = false }
        peakBtn = makeBtn("Find Peak Peel Layer", "#5C4B7A") { runPeakPeelScan() }.apply { isEnabled = false }
        scrubBtns.addView(playBtn, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        scrubBtns.addView(peakBtn, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.3f).apply { leftMargin = dp(6) })
        layerCard.addView(scrubBtns)

        layerInfoText = TextView(this).apply {
            text = "Layer info: --"
            textSize = 11.5f
            setTextColor(Color.parseColor("#AEBCD0"))
            setPadding(0, dp(4), 0, 0)
        }
        layerCard.addView(layerInfoText)
        col.addView(layerCard)

        // Offline Patcher & Direct WiFi Send Card
        val sendCard = makeCard("Offline Exposure Patcher & Local WiFi Send (qCompress)")
        patchExpEdit = makeEdit("2.0", "Normal Exp (s)", InputType.TYPE_CLASS_NUMBER or InputType.TYPE_NUMBER_FLAG_DECIMAL)
        patchBotExpEdit = makeEdit("25.0", "Bottom Exp (s)", InputType.TYPE_CLASS_NUMBER or InputType.TYPE_NUMBER_FLAG_DECIMAL)
        patchLightOffEdit = makeEdit("1.5", "Light-Off (s)", InputType.TYPE_CLASS_NUMBER or InputType.TYPE_NUMBER_FLAG_DECIMAL)
        patchLiftHEdit = makeEdit("5.0", "Lift Height (mm)", InputType.TYPE_CLASS_NUMBER or InputType.TYPE_NUMBER_FLAG_DECIMAL)
        patchLiftSpdEdit = makeEdit("120", "Lift Speed (mm/m)", InputType.TYPE_CLASS_NUMBER or InputType.TYPE_NUMBER_FLAG_DECIMAL)
        patchRetSpdEdit = makeEdit("120", "Retract (mm/m)", InputType.TYPE_CLASS_NUMBER or InputType.TYPE_NUMBER_FLAG_DECIMAL)

        sendCard.addView(makeFieldPair("Normal Exp (s):", patchExpEdit, "Bottom Exp (s):", patchBotExpEdit))
        sendCard.addView(makeFieldPair("Light-Off (s):", patchLightOffEdit, "Lift Height (mm):", patchLiftHEdit))
        sendCard.addView(makeFieldPair("Lift Speed (mm/m):", patchLiftSpdEdit, "Retract (mm/m):", patchRetSpdEdit))

        savePatchBtn = makeBtn("Save Patched .cxdlpv4...", "#293240") { savePatchedDoc() }.apply { isEnabled = false }
        sendCard.addView(savePatchBtn, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply { topMargin = dp(6) })

        val txRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            setPadding(0, dp(6), 0, 0)
        }
        sendBtn = makeBtn("Send to Halot R6", "#2F5D8C") { sendLoadedFile(false) }.apply { isEnabled = false }
        sendPrintBtn = makeBtn("Send & Start Print", "#2B7A4B") { sendLoadedFile(true) }.apply { isEnabled = false }
        cancelUploadBtn = makeBtn("Cancel", "#8A2C2C") {
            wifi.cancelUpload()
            cancelUploadBtn.isEnabled = false
            updateControlStates(wifi.isConnected())
            uploadStatusText.text = "Upload cancelled."
        }.apply { isEnabled = false }
        txRow.addView(sendBtn, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.1f))
        txRow.addView(sendPrintBtn, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.2f).apply { leftMargin = dp(4) })
        txRow.addView(cancelUploadBtn, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 0.7f).apply { leftMargin = dp(4) })
        sendCard.addView(txRow)

        uploadBar = ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal).apply {
            max = 100
            progress = 0
        }
        uploadStatusText = TextView(this).apply {
            text = "Idle — ready for offline WiFi upload"
            textSize = 11.5f
            setTextColor(Color.parseColor("#B5C2D6"))
        }
        sendCard.addView(uploadBar, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(16)).apply { topMargin = dp(6) })
        sendCard.addView(uploadStatusText)
        col.addView(sendCard)

        scroll.addView(col)
        return scroll
    }

    private fun buildFilesTab(): View {
        val scroll = ScrollView(this)
        val card = makeCard("Uploaded Files on Halot R6 (Tap Start Print)")
        filesContainer = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        filesContainer.addView(TextView(this).apply {
            text = "Files uploaded during this session appear here for 1-click Start Print."
            textSize = 12f
            setTextColor(Color.parseColor("#9EB0C6"))
        })
        card.addView(filesContainer)
        scroll.addView(card)
        return scroll
    }

    private fun buildLogTab(): View {
        val col = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(0, dp(2), 0, dp(4))
        }
        logScroll = ScrollView(this).apply {
            background = roundBg("#0D1117", "#303846")
            setPadding(dp(8), dp(8), dp(8), dp(8))
        }
        logText = TextView(this).apply {
            textSize = 10.5f
            typeface = Typeface.MONOSPACE
            setTextColor(Color.parseColor("#CBE1F7"))
            setTextIsSelectable(true)
        }
        logScroll.addView(logText)
        col.addView(logScroll, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f))

        val rawRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            setPadding(0, dp(6), 0, 0)
        }
        rawJsonEdit = makeEdit("""{"cmd":"VERSION_CHECK"}""", "Raw JSON command", InputType.TYPE_CLASS_TEXT)
        val sendRawBtn = makeBtn("Send", "#2F5D8C") {
            val s = rawJsonEdit.text.toString().trim()
            if (s.isNotEmpty()) wifi.sendRawJson(s)
        }
        val copyBtn = makeBtn("Copy", "#293240") {
            val cm = getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
            cm.setPrimaryClip(ClipData.newPlainText("Halot WiFi Log", logText.text))
            toast("Copied WiFi JSON Log to clipboard.")
        }
        val clearBtn = makeBtn("Clear", "#4A2626") {
            logLines.clear()
            logText.text = ""
        }
        rawRow.addView(rawJsonEdit, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1.8f))
        rawRow.addView(sendRawBtn, lpWrap(dp(4)))
        rawRow.addView(copyBtn, lpWrap(dp(4)))
        rawRow.addView(clearBtn, lpWrap(dp(4)))
        col.addView(rawRow)
        return col
    }

    // --- Actions ---

    private fun selectTab(idx: Int) {
        currentTab = idx
        for (i in tabPages.indices) {
            tabPages[i].visibility = if (i == idx) View.VISIBLE else View.GONE
            tabButtons[i].background = roundBg(if (i == idx) "#2F5D8C" else "#232A35")
            tabButtons[i].setTextColor(if (i == idx) Color.WHITE else Color.parseColor("#AEBBD0"))
        }
        if (idx == 3 && logDirty) {
            logDirty = false
            logText.text = logLines.joinToString("\n")
            logScroll.post { if (isUiAlive()) logScroll.fullScroll(View.FOCUS_DOWN) }
        }
    }

    private fun startWifiScan() {
        discoveredList.clear()
        scanBtn.isEnabled = false
        scanBtn.text = "Scanning..."
        val port = portEdit.text.toString().toIntOrNull() ?: 18188
        wifi.discoverPrinters(port)
    }

    private fun toggleConnect() {
        if (wifi.isConnected()) {
            wifi.disconnect()
            return
        }
        val ip = ipEdit.text.toString().trim()
        val port = portEdit.text.toString().toIntOrNull() ?: 18188
        val pin = pinEdit.text.toString()
        if (pin.length > 8) {
            toast("Warning: Creality Halot firmware throws TOKEN_ERROR for passwords > 8 chars!")
        }
        tokenErrorBanner.visibility = View.GONE
        savePrefs()
        wifi.connect(ip, port, pin)
    }

    private fun toggleSimulator() {
        if (!simRunning) {
            val port = portEdit.text.toString().toIntOrNull() ?: 18188
            val pin = pinEdit.text.toString()
            simBtn.isEnabled = false
            safeBg("SIM-START") {
                val ok = simulator.start(port, pin)
                val boundPort = simulator.listeningPort
                postUi {
                    simBtn.isEnabled = true
                    if (ok) {
                        simRunning = true
                        simBtn.text = "Stop Sim"
                        simBtn.background = roundBg("#7A3B8A")
                        ipEdit.setText("127.0.0.1")
                        portEdit.setText(boundPort.toString())
                        wifi.connect("127.0.0.1", boundPort, pin)
                    } else {
                        toast("Virtual Simulator failed to bind port $port.")
                    }
                }
            }
        } else {
            simRunning = false
            simBtn.text = "Virtual Sim"
            simBtn.background = roundBg("#5C4B7A")
            wifi.disconnect()
            safeBg("SIM-STOP") { simulator.stop() }
        }
    }

    private fun syncLiveParamsFromPrinter() {
        val st = wifi.currentStatus()
        if (st.exposureSec > 0.0) liveExpEdit.setText(String.format(Locale.US, "%.2f", st.exposureSec))
        if (st.bottomExposureSec > 0.0) liveBotExpEdit.setText(String.format(Locale.US, "%.1f", st.bottomExposureSec))
        if (st.bottomLayers > 0) liveBotLayersEdit.setText(st.bottomLayers.toString())
        if (st.lightOffSec > 0.0) liveLightOffEdit.setText(String.format(Locale.US, "%.1f", st.lightOffSec))
        if (st.liftHeightMm > 0.0) liveLiftHEdit.setText(String.format(Locale.US, "%.1f", st.liftHeightMm))
        if (st.liftSpeedMmM > 0.0) liveLiftSpdEdit.setText(String.format(Locale.US, "%.0f", st.liftSpeedMmM))
        toast("Synced live parameters from Halot R6.")
    }

    private fun pushLiveParams() {
        val p = LivePrintParams(
            normalExposureSec = liveExpEdit.text.toString().toDoubleOrNull() ?: 2.2,
            bottomExposureSec = liveBotExpEdit.text.toString().toDoubleOrNull() ?: 26.0,
            lightOffSec = liveLightOffEdit.text.toString().toDoubleOrNull() ?: 1.0,
            liftHeightMm = liveLiftHEdit.text.toString().toDoubleOrNull() ?: 8.0,
            liftSpeedMmM = liveLiftSpdEdit.text.toString().toDoubleOrNull() ?: 120.0,
            bottomLayers = liveBotLayersEdit.text.toString().toIntOrNull() ?: 4
        )
        wifi.pushLivePrintParams(p)
        toast("Sent PRINT_PARA_SET to Halot R6.")
    }

    private fun loadCxdlpv4FromUri(uri: Uri) {
        playingLayers = false
        mainHandler.removeCallbacks(playRunnable)
        playBtn.text = "Play Layers"

        var name = "model.cxdlpv4"
        try {
            contentResolver.query(uri, null, null, null, null)?.use { c ->
                val idx = c.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                if (idx >= 0 && c.moveToFirst()) name = c.getString(idx) ?: name
            }
        } catch (_: Exception) {}

        docTitleText.text = "Loading $name..."
        safeBg("LOAD-DOC") {
            val staged = File(cacheDir, "staged_load.cxdlpv4")
            try {
                // Stream file in 64 KB chunks directly to cache -> C++ native memory (avoids Java heap OOM on 100 MB prints!)
                contentResolver.openInputStream(uri)?.use { inp ->
                    staged.outputStream().use { out ->
                        val buf = ByteArray(65536)
                        while (true) {
                            val r = inp.read(buf)
                            if (r <= 0) break
                            out.write(buf, 0, r)
                        }
                        out.flush()
                    }
                } ?: throw IllegalStateException("Cannot read selected file.")

                val jsonStr = HalotNative.loadCxdlpv4FromFile(staged.absolutePath, name)
                val obj = JSONObject(jsonStr)
                if (!obj.optBoolean("ok", false)) {
                    val err = obj.optString("error", "Invalid .cxdlpv4")
                    postUi { toast("Open failed: $err"); docTitleText.text = "Open failed: $err" }
                    return@safeBg
                }
                val thumbArr = HalotNative.renderThumbnailArgb()
                val thumbBmp = if (thumbArr != null && thumbArr.size > 2 &&
                    thumbArr[0] > 0 && thumbArr[1] > 0 &&
                    thumbArr.size >= 2 + thumbArr[0] * thumbArr[1]
                ) {
                    Bitmap.createBitmap(thumbArr, 2, thumbArr[0], thumbArr[0], thumbArr[1], Bitmap.Config.ARGB_8888)
                } else null

                postUi {
                    docLoaded = true
                    docFileName = obj.optString("fileName", name)
                    docLayerCount = obj.optInt("layerCount", 0)
                    docPrintTimeSec = obj.optInt("printTimeS", 0)
                    docTitleText.text = docFileName
                    val crcOk = obj.optBoolean("checksumValid", false)
                    val crcHex = String.format(Locale.US, "0x%08x", obj.optLong("crc32", 0L))
                    val calcHex = String.format(Locale.US, "0x%08x", obj.optLong("computedCrc32", 0L))
                    crcBadge.text = if (crcOk) "CRC32 OK ($crcHex)" else "CRC32 MISMATCH ($crcHex != $calcHex)"
                    crcBadge.background = roundBg(if (crcOk) "#1E5631" else "#7A1F1F")
                    crcBadge.setTextColor(Color.parseColor(if (crcOk) "#B9F6CA" else "#FFCDD2"))

                    docMetaText.text = String.format(
                        Locale.US,
                        "Machine: %s (%s v%d) | Size: %s\n" +
                        "LCD: %dx%d px (%.1fx%.1fx%.0f mm)\n" +
                        "Layers: %d (Bot: %d) | Height: %.3f mm\n" +
                        "Exp: %.2f s (Bot: %.1f s) | Time: %s\n" +
                        "Resin: %.2f mL (~%.1f g)",
                        obj.optString("machineName"), obj.optString("magic"), obj.optInt("version"),
                        formatBytes(obj.optLong("fileSize")),
                        obj.optInt("resX"), obj.optInt("resY"),
                        obj.optDouble("displayW"), obj.optDouble("displayH"), obj.optDouble("machineZ"),
                        docLayerCount, obj.optInt("bottomLayers"), obj.optDouble("layerHeight"),
                        obj.optDouble("exposureS"), obj.optDouble("bottomExposureS"),
                        formatDuration(obj.optInt("printTimeS")),
                        obj.optDouble("volumeMl"), obj.optDouble("weightG")
                    )
                    if (thumbBmp != null) {
                        docThumbBmp = thumbBmp
                        thumbView.setImageBitmap(thumbBmp)
                    } else {
                        docThumbBmp = null
                    }
                    lastLivePreviewLayer = -1
                    refreshLivePrintPreview(lastPrinterStatus, force = true)

                    patchExpEdit.setText(String.format(Locale.US, "%.2f", obj.optDouble("exposureS", 2.0)))
                    patchBotExpEdit.setText(String.format(Locale.US, "%.1f", obj.optDouble("bottomExposureS", 25.0)))
                    patchLightOffEdit.setText(String.format(Locale.US, "%.1f", obj.optDouble("lightOffS", 1.5)))
                    patchLiftHEdit.setText(String.format(Locale.US, "%.1f", obj.optDouble("liftHeightMm", 5.0)))
                    patchLiftSpdEdit.setText(String.format(Locale.US, "%.0f", obj.optDouble("liftSpeedMmM", 120.0)))
                    patchRetSpdEdit.setText(String.format(Locale.US, "%.0f", obj.optDouble("retractSpeedMmM", 120.0)))

                    layerSeek.isEnabled = docLayerCount > 0
                    layerSeek.max = max(0, docLayerCount - 1)
                    layerSeek.progress = 0
                    playBtn.isEnabled = docLayerCount > 0
                    peakBtn.isEnabled = docLayerCount > 0
                    savePatchBtn.isEnabled = true
                    updateControlStates(wifi.isConnected())
                    if (docLayerCount > 0) renderLayerAsync(0)
                }
            } finally {
                try { staged.delete() } catch (_: Exception) {}
            }
        }
    }

    private fun renderLayerAsync(idx: Int) {
        pendingDocLayerIdx.set(idx)
        safeBg("RENDER-LAYER") {
            // Skip stale queued scrub frames so fast SeekBar dragging never piles up Bitmaps / OOMs
            if (pendingDocLayerIdx.get() != idx) return@safeBg
            val arr = HalotNative.renderLayerArgb(idx, 560) ?: return@safeBg
            if (arr.size < 6) return@safeBg
            val w = arr[0]
            val h = arr[1]
            if (w <= 0 || h <= 0 || arr.size < 5 + w * h) return@safeBg
            if (pendingDocLayerIdx.get() != idx) return@safeBg
            val curedPx = (arr[2].toLong() and 0xFFFFFFFFL) or ((arr[3].toLong() and 0xFFFFFFFFL) shl 32)
            val areaMm2 = arr[4].toDouble() / 100.0
            val bmp = Bitmap.createBitmap(arr, 5, w, w, h, Bitmap.Config.ARGB_8888)
            val meta = JSONObject(HalotNative.getLayerMetaJson(idx))

            postUi {
                if (pendingDocLayerIdx.get() != idx) return@postUi
                layerView.setImageBitmap(bmp)
                layerInfoText.text = String.format(
                    Locale.US,
                    "Layer %d / %d (Z=%.3f mm, %s) | Exp %.2fs, Lift %.1fmm @ %.0fmm/m\nUV Cured Area: %.2f mm^2 (%d px)",
                    idx + 1, docLayerCount, meta.optDouble("zMm"),
                    if (meta.optBoolean("isBottom")) "Bottom" else "Normal",
                    meta.optDouble("exposureS"), meta.optDouble("liftHeightMm"), meta.optDouble("liftSpeedMmM"),
                    areaMm2, curedPx
                )
            }
        }
    }

    private fun togglePlayLayers() {
        playingLayers = !playingLayers
        playBtn.text = if (playingLayers) "Pause" else "Play Layers"
        if (playingLayers) mainHandler.post(playRunnable) else mainHandler.removeCallbacks(playRunnable)
    }

    private fun runPeakPeelScan() {
        if (!docLoaded) return
        peakBtn.isEnabled = false
        peakBtn.text = "Scanning..."
        safeBg("PEAK-PEEL") {
            val r = JSONObject(HalotNative.scanPeakPeelJson())
            postUi {
                peakBtn.isEnabled = true
                peakBtn.text = "Find Peak Peel Layer"
                if (!r.optBoolean("ok", false)) return@postUi
                val pIdx = r.optInt("peakLayer", 0)
                layerSeek.progress = pIdx
                AlertDialog.Builder(this)
                    .setTitle("Peak FEP Peel Suction Layer")
                    .setMessage(
                        String.format(
                            Locale.US,
                            "Worst Cross-Section: Layer %d (Z = %.3f mm)\n\n" +
                            "Peak Cured Area: %.2f mm^2 (%.2f%% of LCD)\n" +
                            "Voxel Resin Volume: %.2f mL\n\n" +
                            "Jumped layer viewer to Layer %d.",
                            pIdx + 1, r.optDouble("peakZ"),
                            r.optDouble("peakAreaMm2"), r.optDouble("peakLcdPercent"),
                            r.optDouble("totalVolumeMl"), pIdx + 1
                        )
                    )
                    .setPositiveButton("OK", null)
                    .show()
            }
        }
    }

    private fun savePatchedDoc() {
        if (!docLoaded) return
        // Snapshot EditText fields safely ON THE MAIN UI THREAD before dispatching background work!
        val nExp = patchExpEdit.text.toString().toFloatOrNull() ?: 2.0f
        val bExp = patchBotExpEdit.text.toString().toFloatOrNull() ?: 25.0f
        val loff = patchLightOffEdit.text.toString().toFloatOrNull() ?: 1.5f
        val liftH = patchLiftHEdit.text.toString().toFloatOrNull() ?: 5.0f
        val liftSpd = patchLiftSpdEdit.text.toString().toFloatOrNull() ?: 120.0f
        val retSpd = patchRetSpdEdit.text.toString().toFloatOrNull() ?: 120.0f
        val base = docFileName.removeSuffix(".cxdlpv4")

        safeBg("PATCH-DOC") {
            val staged = File(cacheDir, "staged_patched.cxdlpv4")
            val ok = HalotNative.savePatchedCxdlpv4ToFile(staged.absolutePath, nExp, bExp, loff, liftH, liftSpd, retSpd)
            postUi {
                if (!ok || !staged.exists()) {
                    toast("Patch failed.")
                } else {
                    pendingPatchedFile = staged
                    createPatchLauncher.launch("${base}_patched.cxdlpv4")
                }
            }
        }
    }

    private fun sendLoadedFile(startAfter: Boolean) {
        if (!docLoaded) {
            toast("Open a .cxdlpv4 file first.")
            return
        }
        if (!wifi.isConnected()) {
            toast("Connect to your Halot R6 on the Printer tab first.")
            return
        }
        val fname = docFileName
        safeBg("SEND-FILE") {
            val totalSize = HalotNative.getLoadedFileSize()
            postUi {
                if (totalSize <= 0L) {
                    toast("No file bytes loaded.")
                    return@postUi
                }
                if (wifi.uploadCxdlpv4FromNative(fname, totalSize, startAfter)) {
                    sendBtn.isEnabled = false
                    sendPrintBtn.isEnabled = false
                    cancelUploadBtn.isEnabled = true
                }
            }
        }
    }

    // --- HalotWifiListener callbacks (marshalled onto UI thread with lifecycle guards) ---

    override fun onConnectionChanged(connected: Boolean, message: String) {
        postUi {
            if (!connected) {
                liveParamsSyncedOnce = false
                if (elapsedRunning && elapsedSegStartMs >= 0L) {
                    elapsedAccumMs += (SystemClock.elapsedRealtime() - elapsedSegStartMs).coerceAtLeast(0L)
                    elapsedRunning = false
                    elapsedSegStartMs = -1L
                }
                mainHandler.removeCallbacks(elapsedTickRunnable)
                elapsedStateTag = "OFFLINE"
                refreshElapsedHud()
            }
            connectBtn.text = if (connected) "Disconnect" else "Connect"
            connectBtn.background = roundBg(if (connected) "#8A2C2C" else "#2B7A4B")
            updateControlStates(connected)
            toast(message)
        }
    }

    override fun onTokenError(detail: String) {
        postUi {
            tokenErrorBanner.text = "TOKEN ERROR: $detail"
            tokenErrorBanner.visibility = View.VISIBLE
            pinEdit.background = roundBg("#2B1414", "#E55353")
        }
    }

    override fun onStatusUpdated(st: HalotPrinterStatus, history: List<TelemetrySample>) {
        postUi {
            lastPrinterStatus = st
            updateElapsedTimerFromStatus(st)

            val upper = st.state.uppercase(Locale.US)
            stateBadge.text = if (st.connected) "${st.machineName} — $upper" else upper
            val (bg, fg) = when {
                st.tokenError || st.state == "TOKEN_ERROR" || st.state == "Error" -> "#7A1F1F" to "#FFCDD2"
                st.state == "Printing" -> "#1E5631" to "#B9F6CA"
                st.state == "Paused" -> "#6B4B18" to "#FFE082"
                st.connected -> "#1E4466" to "#C4E2FF"
                else -> "#2C3340" to "#DDE4EF"
            }
            stateBadge.background = roundBg(bg)
            stateBadge.setTextColor(Color.parseColor(fg))

            if (st.connected && !st.tokenError && st.authenticated && st.rxPackets > 0 && tokenErrorBanner.visibility == View.VISIBLE) {
                tokenErrorBanner.visibility = View.GONE
                pinEdit.background = roundBg("#10141B", "#303846")
            }

            val rttStr = if (st.rttMs >= 0.0) String.format(Locale.US, "%.1f ms", st.rttMs) else "-- ms"
            val health = when {
                !st.connected -> "OFFLINE"
                st.tokenError -> "TOKEN_ERROR"
                st.rxPackets == 0L && st.txPackets > 0L -> "NO REPLY YET"
                else -> "LIVE"
            }
            linkBadge.text = "Link: $health | TX: ${st.txPackets}  RX: ${st.rxPackets} | RTT: $rttStr"
            val bad = !st.connected || st.tokenError || (st.rxPackets == 0L && st.txPackets >= 2L)
            linkBadge.background = roundBg(if (bad) "#3D2222" else "#172B22")
            linkBadge.setTextColor(Color.parseColor(if (bad) "#FFCDD2" else "#8EF0B4"))

            printProgBar.progress = (st.progressPercent * 10.0).toInt().coerceIn(0, 1000)
            printProgText.text = String.format(Locale.US, "%.1f%% (Layer %d / %d)", st.progressPercent, st.currentLayer, st.totalLayers)
            sparklineView.setSamples(history)

            // Update Highlighted Hero Print HUD
            val activePrint = (st.state == "Printing" || st.state == "Paused")
            hudRemainingVal.text = if (activePrint || st.remainingSec > 0) formatClock(st.remainingSec) else "--:--:--"
            hudRemainingSub.text = when {
                st.state == "Paused" -> "Paused"
                activePrint -> baseFileName(st.activeFile).ifEmpty { "Printing" }
                else -> st.state
            }
            hudLayerVal.text = "${st.currentLayer} / ${st.totalLayers}"
            val zCur = if (st.layerThicknessMm > 0.0 && st.currentLayer > 0) st.currentLayer * st.layerThicknessMm else 0.0
            hudLayerSub.text = if (zCur > 0.0) {
                String.format(Locale.US, "%.1f%% • Z %.2fmm", st.progressPercent, zCur)
            } else {
                String.format(Locale.US, "%.1f%%", st.progressPercent)
            }
            refreshElapsedHud()
            refreshLivePrintPreview(st, force = false)
            btnPause.text = when (st.state) {
                "Paused" -> "Resume Print"
                "Printing" -> "Pause Print"
                else -> "Pause / Resume"
            }

            if (st.connected && !st.tokenError && !liveParamsSyncedOnce && st.hasPrintParams && st.exposureSec > 0.0) {
                liveParamsSyncedOnce = true
                liveExpEdit.setText(String.format(Locale.US, "%.2f", st.exposureSec))
                if (st.bottomExposureSec > 0.0) liveBotExpEdit.setText(String.format(Locale.US, "%.1f", st.bottomExposureSec))
                if (st.bottomLayers > 0) liveBotLayersEdit.setText(st.bottomLayers.toString())
                if (st.lightOffSec > 0.0) liveLightOffEdit.setText(String.format(Locale.US, "%.1f", st.lightOffSec))
                if (st.liftHeightMm > 0.0) liveLiftHEdit.setText(String.format(Locale.US, "%.1f", st.liftHeightMm))
                if (st.liftSpeedMmM > 0.0) liveLiftSpdEdit.setText(String.format(Locale.US, "%.0f", st.liftSpeedMmM))
            }

            val camStr = if (st.cameraState >= 0) (if (st.cameraState > 0) "Ready (1)" else "Off (0)") else "N/A"
            val modeStr = if (st.printMode >= 0) (if (st.printMode == 0) "Standard (0)" else "Fast (${st.printMode})") else "N/A"
            val expStr = when {
                st.hasPrintParams -> String.format(
                    Locale.US,
                    "%.2fs (Bot %.1fs x%d, LOff %.1fs, Lift %.1fmm @ %.0fmm/m)",
                    st.exposureSec, st.bottomExposureSec, st.bottomLayers, st.lightOffSec, st.liftHeightMm, st.liftSpeedMmM
                )
                st.connected && st.rxPackets > 0 && st.state == "Idle" ->
                    "Idle (Halot R6 populates exposure/layer fields while printing)"
                else -> "Waiting for printer telemetry..."
            }
            telemetryText.text = String.format(
                Locale.US,
                "Printer: %s (FW: %s) | Cam: %s | Mode: %s\n" +
                "Active File: %s | Resin: %s\n" +
                "Remaining: %s | Layer Height: %s\n" +
                "Live Params: %s\n" +
                "Last RX: %s",
                st.machineName, st.firmware, camStr, modeStr,
                st.activeFile.ifEmpty { "--" }, st.resinName.ifEmpty { "--" },
                formatDuration(st.remainingSec),
                if (st.layerThicknessMm > 0.0) String.format(Locale.US, "%.3f mm", st.layerThicknessMm) else "--",
                expStr,
                st.lastRxPreview.ifEmpty { "--" }
            )
        }
    }

    override fun onFilesUpdated(files: List<PrinterFileEntry>) {
        postUi {
            filesContainer.removeAllViews()
            if (files.isEmpty()) {
                filesContainer.addView(TextView(this).apply {
                    text = "No uploaded files tracked yet."
                    setTextColor(Color.parseColor("#9EB0C6"))
                })
                return@postUi
            }
            for (f in files) {
                val row = LinearLayout(this).apply {
                    orientation = LinearLayout.HORIZONTAL
                    gravity = Gravity.CENTER_VERTICAL
                    setPadding(dp(8), dp(8), dp(8), dp(8))
                    background = roundBg("#10141B", "#303846")
                }
                val info = TextView(this).apply {
                    text = "${f.name}\n${formatBytes(f.sizeBytes)}"
                    textSize = 12f
                    setTextColor(Color.parseColor("#E6EDF7"))
                }
                val startBtn = makeBtn("Start Print", "#2B7A4B") { wifi.startPrint(f.name) }
                row.addView(info, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
                row.addView(startBtn, lpWrap(dp(6)))
                filesContainer.addView(row, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply {
                    bottomMargin = dp(6)
                })
            }
        }
    }

    override fun onUploadProgress(sent: Long, total: Long, label: String) {
        postUi {
            val pct = if (total > 0L) ((sent * 100L) / total).toInt().coerceIn(0, 100) else 0
            uploadBar.progress = pct
            uploadStatusText.text = label
        }
    }

    override fun onUploadFinished(ok: Boolean, message: String) {
        postUi {
            cancelUploadBtn.isEnabled = false
            updateControlStates(wifi.isConnected())
            uploadBar.progress = if (ok) 100 else 0
            uploadStatusText.text = message
            toast(message)
        }
    }

    override fun onProtocolLog(direction: String, payload: String) {
        postUi {
            val line = "[${timeFmt.format(Date())}] [$direction] $payload"
            logLines.addLast(line)
            while (logLines.size > 220) logLines.removeFirst()
            if (currentTab == 3) {
                logDirty = false
                logText.text = logLines.joinToString("\n")
                logScroll.post { if (isUiAlive()) logScroll.fullScroll(View.FOCUS_DOWN) }
            } else {
                logDirty = true
            }
        }
    }

    override fun onPrinterDiscovered(printer: DiscoveredPrinter) {
        postUi { discoveredList.add(printer) }
    }

    override fun onDiscoveryFinished(count: Int) {
        postUi {
            scanBtn.isEnabled = true
            scanBtn.text = "Scan WiFi"
            if (discoveredList.isEmpty()) {
                toast("No Halot R6 found on port ${portEdit.text}. Enter its IP manually.")
            } else {
                val labels = discoveredList.map { "${it.name} (${it.ip}:${it.port} — ${it.source})" }.toTypedArray()
                AlertDialog.Builder(this)
                    .setTitle("Discovered Local WiFi Printers")
                    .setItems(labels) { _, which ->
                        val p = discoveredList[which]
                        ipEdit.setText(p.ip)
                        portEdit.setText(p.port.toString())
                    }
                    .setNegativeButton("Close", null)
                    .show()
            }
        }
    }

    // --- Helpers ---

    private fun updateControlStates(connected: Boolean) {
        btnPause.isEnabled = connected
        btnStop.isEnabled = connected
        btnRefresh.isEnabled = connected
        btnLiveRead.isEnabled = connected
        btnLivePush.isEnabled = connected
        sendBtn.isEnabled = connected && docLoaded
        sendPrintBtn.isEnabled = connected && docLoaded
    }

    private fun loadPrefs() {
        val sp = getSharedPreferences("halot_companion", Context.MODE_PRIVATE)
        ipEdit.setText(sp.getString("ip", "192.168.1.100"))
        portEdit.setText(sp.getInt("port", 18188).toString())
        pinEdit.setText(sp.getString("pin", ""))
    }

    private fun savePrefs() {
        getSharedPreferences("halot_companion", Context.MODE_PRIVATE).edit()
            .putString("ip", ipEdit.text.toString().trim())
            .putInt("port", portEdit.text.toString().toIntOrNull() ?: 18188)
            .putString("pin", pinEdit.text.toString())
            .apply()
    }

    private fun makeCard(title: String): LinearLayout {
        return LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            background = roundBg("#1B212B", "#2D3644")
            setPadding(dp(10), dp(8), dp(10), dp(10))
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { topMargin = dp(8) }
            addView(TextView(context).apply {
                text = title
                textSize = 12.5f
                setTypeface(null, Typeface.BOLD)
                setTextColor(Color.parseColor("#9EC4F0"))
                setPadding(0, 0, 0, dp(6))
            })
        }
    }

    private fun makeFieldPair(l1: String, e1: EditText, l2: String, e2: EditText): LinearLayout {
        val row = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            setPadding(0, dp(4), 0, 0)
        }
        fun col(lbl: String, ed: EditText) = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            addView(TextView(context).apply {
                text = lbl
                textSize = 11f
                setTextColor(Color.parseColor("#9EB0C6"))
            })
            addView(ed)
        }
        row.addView(col(l1, e1), LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        row.addView(col(l2, e2), LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply { leftMargin = dp(8) })
        return row
    }

    private fun makeEdit(initial: String, hintText: String, inputTypeFlags: Int): EditText {
        return EditText(this).apply {
            setText(initial)
            hint = hintText
            inputType = inputTypeFlags
            textSize = 13f
            setTextColor(Color.parseColor("#E6EDF7"))
            setHintTextColor(Color.parseColor("#6B7A8F"))
            background = roundBg("#10141B", "#303846")
            setPadding(dp(8), dp(7), dp(8), dp(7))
            isSingleLine = true
        }
    }

    private fun makeBtn(label: String, bgHex: String, onClick: () -> Unit): Button {
        return Button(this).apply {
            text = label
            isAllCaps = false
            textSize = 12f
            setTextColor(Color.WHITE)
            background = roundBg(bgHex)
            setPadding(dp(10), dp(7), dp(10), dp(7))
            minHeight = dp(38)
            minimumHeight = dp(38)
            setOnClickListener { onClick() }
        }
    }

    private fun makeBadge(label: String, bgHex: String, fgHex: String): TextView {
        return TextView(this).apply {
            text = label
            textSize = 10.5f
            setTypeface(null, Typeface.BOLD)
            setPadding(dp(8), dp(4), dp(8), dp(4))
            background = roundBg(bgHex)
            setTextColor(Color.parseColor(fgHex))
        }
    }

    private fun roundBg(fillHex: String, strokeHex: String? = null): GradientDrawable {
        return GradientDrawable().apply {
            cornerRadius = dp(6).toFloat()
            setColor(Color.parseColor(fillHex))
            if (strokeHex != null) setStroke(dp(1), Color.parseColor(strokeHex))
        }
    }

    private fun lpWrap(leftDp: Int = 0) = LinearLayout.LayoutParams(
        LinearLayout.LayoutParams.WRAP_CONTENT,
        LinearLayout.LayoutParams.WRAP_CONTENT
    ).apply { leftMargin = leftDp }

    private fun dp(v: Int): Int = (v * resources.displayMetrics.density).toInt()
    private fun toast(msg: String) = Toast.makeText(this, msg, Toast.LENGTH_SHORT).show()

    private fun currentElapsedSeconds(): Int {
        var total = elapsedAccumMs
        if (elapsedRunning && elapsedSegStartMs >= 0L) {
            val segMs = (SystemClock.elapsedRealtime() - elapsedSegStartMs).coerceAtLeast(0L)
            total += if (hasPrintingRemainRef) segMs.coerceAtMost(65000L) else segMs
        }
        return (total / 1000L).coerceAtLeast(0L).toInt()
    }

    private fun updateElapsedTimerFromStatus(st: HalotPrinterStatus) {
        val now = SystemClock.elapsedRealtime()
        if (!st.connected) {
            if (elapsedRunning) {
                elapsedAccumMs = currentElapsedSeconds().toLong() * 1000L
                elapsedRunning = false
                elapsedSegStartMs = -1L
            }
            mainHandler.removeCallbacks(elapsedTickRunnable)
            elapsedStateTag = "OFFLINE"
            return
        }

        val printerBase = baseFileName(st.activeFile)
        val jobKey = "${printerBase.lowercase(Locale.US)}#${st.totalLayers}"
        val matchedDoc = docLoaded && printerBase.isNotEmpty() && printerBase.equals(docFileName, ignoreCase = true)
        val docTotalSec = if (matchedDoc) docPrintTimeSec else 0

        when (st.state) {
            "Printing" -> {
                val isNewJob = (elapsedStateTag == "IDLE" || elapsedStateTag == "DONE" || elapsedStateTag == "STOPPED") ||
                    (st.activeFile.isNotEmpty() && elapsedJobKey.isNotEmpty() && jobKey != elapsedJobKey)
                val wasPausedOrOffline = (!elapsedRunning && !isNewJob)

                if (isNewJob) {
                    elapsedJobKey = jobKey
                    elapsedTotalRefSec = 0
                    hasPrintingRemainRef = false
                    lastPrintingRemainSec = st.remainingSec

                    if (st.remainingSec > 0) {
                        elapsedTotalRefSec = when {
                            docTotalSec > st.remainingSec -> docTotalSec
                            st.currentLayer > 1 && st.totalLayers > st.currentLayer -> {
                                val frac = (st.currentLayer.toDouble() / st.totalLayers.toDouble()).coerceIn(0.0, 0.98)
                                Math.round(st.remainingSec.toDouble() / (1.0 - frac).coerceAtLeast(0.02)).toInt()
                            }
                            else -> st.remainingSec
                        }
                        val refElapsedSec = (elapsedTotalRefSec - st.remainingSec).coerceAtLeast(0)
                        elapsedAccumMs = refElapsedSec.toLong() * 1000L
                        hasPrintingRemainRef = true
                    } else {
                        elapsedAccumMs = 0L
                    }
                    elapsedSegStartMs = now
                    elapsedRunning = true
                    mainHandler.removeCallbacks(elapsedTickRunnable)
                    mainHandler.postDelayed(elapsedTickRunnable, 1000L)
                } else {
                    val curElSec = currentElapsedSeconds()
                    if (st.remainingSec > 0) {
                        if (wasPausedOrOffline) {
                            lastPrintingRemainSec = st.remainingSec
                            elapsedTotalRefSec = curElSec + st.remainingSec
                            hasPrintingRemainRef = true
                            elapsedSegStartMs = now
                            elapsedRunning = true
                            mainHandler.removeCallbacks(elapsedTickRunnable)
                            mainHandler.postDelayed(elapsedTickRunnable, 1000L)
                        } else if (!hasPrintingRemainRef) {
                            elapsedTotalRefSec = if (docTotalSec > st.remainingSec) docTotalSec else (curElSec + st.remainingSec)
                            lastPrintingRemainSec = st.remainingSec
                            hasPrintingRemainRef = true
                            if (elapsedTotalRefSec > st.remainingSec) {
                                val refMs = (elapsedTotalRefSec - st.remainingSec).toLong() * 1000L
                                if (refMs > elapsedAccumMs) {
                                    elapsedAccumMs = refMs
                                    elapsedSegStartMs = now
                                }
                            }
                        } else if (st.remainingSec < lastPrintingRemainSec) {
                            val deltaRem = lastPrintingRemainSec - st.remainingSec
                            val byDeltaMs = elapsedAccumMs + deltaRem.toLong() * 1000L
                            val byTotalMs = if (elapsedTotalRefSec > st.remainingSec) {
                                (elapsedTotalRefSec - st.remainingSec).toLong() * 1000L
                            } else 0L
                            elapsedAccumMs = max(byDeltaMs, byTotalMs)
                            lastPrintingRemainSec = st.remainingSec
                            elapsedSegStartMs = now
                        } else if (st.remainingSec > lastPrintingRemainSec) {
                            elapsedAccumMs = curElSec.toLong() * 1000L
                            elapsedTotalRefSec = curElSec + st.remainingSec
                            lastPrintingRemainSec = st.remainingSec
                            elapsedSegStartMs = now
                        }
                    }
                    if (!elapsedRunning) {
                        elapsedSegStartMs = now
                        elapsedRunning = true
                        mainHandler.removeCallbacks(elapsedTickRunnable)
                        mainHandler.postDelayed(elapsedTickRunnable, 1000L)
                    }
                }
                elapsedStateTag = if (hasPrintingRemainRef) "PRINTING (REF REM)" else "PRINTING"
            }
            "Paused" -> {
                if (elapsedRunning) {
                    elapsedAccumMs = currentElapsedSeconds().toLong() * 1000L
                    elapsedRunning = false
                    elapsedSegStartMs = -1L
                }
                mainHandler.removeCallbacks(elapsedTickRunnable)
                elapsedStateTag = "PAUSED"
            }
            "Finished", "Completed" -> {
                if (elapsedRunning) {
                    elapsedAccumMs = currentElapsedSeconds().toLong() * 1000L
                    elapsedRunning = false
                    elapsedSegStartMs = -1L
                }
                if (hasPrintingRemainRef && elapsedTotalRefSec > 0 && st.remainingSec == 0) {
                    elapsedAccumMs = max(elapsedAccumMs, elapsedTotalRefSec.toLong() * 1000L)
                }
                mainHandler.removeCallbacks(elapsedTickRunnable)
                elapsedStateTag = "DONE"
            }
            "Stopped", "Error" -> {
                if (elapsedRunning) {
                    elapsedAccumMs = currentElapsedSeconds().toLong() * 1000L
                    elapsedRunning = false
                    elapsedSegStartMs = -1L
                }
                mainHandler.removeCallbacks(elapsedTickRunnable)
                elapsedStateTag = st.state.uppercase(Locale.US)
            }
            else -> {
                if (elapsedRunning) {
                    elapsedAccumMs = currentElapsedSeconds().toLong() * 1000L
                    elapsedRunning = false
                    elapsedSegStartMs = -1L
                }
                mainHandler.removeCallbacks(elapsedTickRunnable)
                if (st.activeFile.isEmpty()) {
                    elapsedAccumMs = 0L
                    elapsedTotalRefSec = 0
                    lastPrintingRemainSec = 0
                    hasPrintingRemainRef = false
                    elapsedJobKey = ""
                }
                elapsedStateTag = "IDLE"
            }
        }
    }

    private fun refreshElapsedHud() {
        hudElapsedVal.text = formatClock(currentElapsedSeconds())
        hudElapsedSub.text = elapsedStateTag
        val col = when {
            elapsedStateTag.startsWith("PRINTING") -> "#8EF0B4"
            elapsedStateTag == "PAUSED" -> "#FFE082"
            else -> "#9BB0C9"
        }
        hudElapsedSub.setTextColor(Color.parseColor(col))
    }

    private fun refreshLivePrintPreview(st: HalotPrinterStatus, force: Boolean) {
        val active = (st.state == "Printing" || st.state == "Paused")
        val printerBase = baseFileName(st.activeFile)
        val matched = docLoaded && active && printerBase.isNotEmpty() &&
            printerBase.equals(docFileName, ignoreCase = true)

        if (active && !matched) {
            liveThumbView.setImageDrawable(null)
            liveSliceView.setImageDrawable(null)
            livePreviewCaption.text =
                "Printing: ${printerBase.ifEmpty { "(unknown)" }} (Layer ${st.currentLayer} / ${st.totalLayers})\n" +
                "Open the matching local .cxdlpv4 file to show the 3D miniature and active UV layer slice.\n" +
                "(Halot R6 :18188 does not stream thumbnails back from printer flash.)"
            btnLoadMatching.visibility = View.VISIBLE
            lastLivePreviewLayer = -1
            return
        }

        if (!docLoaded) {
            liveThumbView.setImageDrawable(null)
            liveSliceView.setImageDrawable(null)
            livePreviewCaption.text =
                "No .cxdlpv4 loaded. Open a .cxdlpv4 file to show the 3D model miniature and track the active UV layer slice."
            btnLoadMatching.visibility = View.VISIBLE
            lastLivePreviewLayer = -1
            return
        }

        liveThumbView.setImageBitmap(docThumbBmp)
        btnLoadMatching.visibility = if (matched) View.GONE else View.VISIBLE

        val targetIdx = if (matched && docLayerCount > 0) {
            (if (st.currentLayer > 0) st.currentLayer - 1 else 0).coerceIn(0, docLayerCount - 1)
        } else 0

        if (!force && lastLivePreviewFile == docFileName && lastLivePreviewLayer == targetIdx) {
            return
        }
        lastLivePreviewFile = docFileName
        lastLivePreviewLayer = targetIdx

        if (docLayerCount <= 0) return
        val fileSnapshot = docFileName
        val layerCountSnap = docLayerCount
        pendingLiveLayerIdx.set(targetIdx)
        safeBg("LIVE-SLICE") {
            if (pendingLiveLayerIdx.get() != targetIdx) return@safeBg
            val raw = HalotNative.renderLayerArgb(targetIdx, 420)
            val metaJson = HalotNative.getLayerMetaJson(targetIdx)
            if (raw == null || raw.size <= 5) return@safeBg
            val w = raw[0]
            val h = raw[1]
            if (w <= 0 || h <= 0 || raw.size < 5 + w * h) return@safeBg
            if (pendingLiveLayerIdx.get() != targetIdx) return@safeBg
            val areaMm2 = raw[4] / 100.0
            val bmp = Bitmap.createBitmap(raw, 5, w, w, h, Bitmap.Config.ARGB_8888)
            val meta = JSONObject(metaJson)
            postUi {
                if (!docLoaded || docFileName != fileSnapshot || pendingLiveLayerIdx.get() != targetIdx) return@postUi
                liveSliceView.setImageBitmap(bmp)
                val zMm = meta.optDouble("zMm", 0.0)
                val expS = meta.optDouble("exposureS", 0.0)
                livePreviewCaption.text = if (matched) {
                    String.format(
                        Locale.US,
                        "LIVE SYNCED: %s\nActive Slice: Layer %d / %d (Z=%.2fmm) | Area %.1f mm² | Exp %.2fs",
                        fileSnapshot, targetIdx + 1, layerCountSnap, zMm, areaMm2, expS
                    )
                } else {
                    String.format(
                        Locale.US,
                        "Loaded Locally (Idle): %s\nLayer 1 / %d ready (Z=%.2fmm, Area %.1f mm²). Auto-syncs when printed.",
                        fileSnapshot, layerCountSnap, zMm, areaMm2
                    )
                }
            }
        }
    }

    private fun baseFileName(path: String): String {
        val t = path.trim()
        val slash = t.lastIndexOf('/')
        val bslash = t.lastIndexOf('\\')
        val idx = max(slash, bslash)
        return if (idx >= 0 && idx + 1 < t.length) t.substring(idx + 1) else t
    }

    private fun formatClock(sec: Int): String {
        val s = sec.coerceAtLeast(0)
        val h = s / 3600
        val m = (s % 3600) / 60
        val r = s % 60
        return String.format(Locale.US, "%02d:%02d:%02d", h, m, r)
    }

    private fun formatDuration(sec: Int): String {
        val h = sec / 3600
        val m = (sec % 3600) / 60
        val s = sec % 60
        return if (h > 0) String.format(Locale.US, "%dh %02dm %02ds", h, m, s)
        else String.format(Locale.US, "%dm %02ds", m, s)
    }

    private fun formatBytes(b: Long): String = when {
        b >= 1024L * 1024L -> String.format(Locale.US, "%.2f MiB", b / (1024.0 * 1024.0))
        b >= 1024L -> String.format(Locale.US, "%.1f KiB", b / 1024.0)
        else -> "$b B"
    }
}
