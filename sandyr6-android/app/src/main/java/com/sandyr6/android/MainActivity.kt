package com.sandyr6.android

import android.graphics.Color
import android.graphics.Typeface
import android.net.Uri
import android.os.Bundle
import android.view.Gravity
import android.view.View
import android.widget.Button
import android.widget.CheckBox
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.HorizontalScrollView
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.Spinner
import android.widget.TextView
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import org.json.JSONObject
import java.io.File
import java.util.Locale
import java.util.concurrent.Executors

class MainActivity : AppCompatActivity() {

    private lateinit var glView: ViewportGLView
    private lateinit var statusBar: TextView
    private lateinit var toolBtn: Button
    private lateinit var shadeBtn: Button
    private lateinit var drawerFrame: FrameLayout
    private lateinit var drawerCloseBtn: Button
    private lateinit var outlinerContainer: LinearLayout

    // Transform tab inputs (auto-populated from selected object)
    private lateinit var posXEd: EditText
    private lateinit var posYEd: EditText
    private lateinit var posZEd: EditText
    private lateinit var rotXEd: EditText
    private lateinit var rotYEd: EditText
    private lateinit var rotZEd: EditText
    private lateinit var sclXEd: EditText
    private lateinit var sclYEd: EditText
    private lateinit var sclZEd: EditText
    private lateinit var sizeTargetEd: EditText
    private lateinit var sizeAxisSp: Spinner
    private lateinit var sizeUniformCb: CheckBox

    // Slice tab inputs (kept in sync with Estimate & Supports tabs!)
    private lateinit var sliceLayerHEd: EditText
    private lateinit var sliceExpEd: EditText
    private lateinit var sliceBotExpEd: EditText
    private lateinit var sliceBotLayersEd: EditText
    private lateinit var sliceLoffEd: EditText
    private lateinit var sliceLiftHEd: EditText
    private lateinit var sliceLiftSpdEd: EditText
    private lateinit var sliceResultBox: TextView

    private lateinit var supportsCtrl: SupportsTabController
    private lateinit var estimateCtrl: EstimateTabController
    private lateinit var strengthCtrl: StrengthTabController
    private lateinit var cureCtrl: CureTimeTabController
    private lateinit var uvSimCtrl: UvSimTabController

    private val tabButtons = ArrayList<Button>()
    private val tabViews = ArrayList<View>()
    private var activeTabIdx = -1 // -1 = full-screen 3D viewport (drawer collapsed)
    private var shadingModeIdx = 0

    private val bgExecutor = Executors.newSingleThreadExecutor()
    private var pendingSliceFile: File? = null
    private var pendingSelectedIncludeSupports = false

    private val openSr6Launcher = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri == null) return@registerForActivityResult
        bgExecutor.execute {
            val tmp = File(cacheDir, "opened_project.sr6")
            contentResolver.openInputStream(uri)?.use { input ->
                tmp.outputStream().use { output -> input.copyTo(output) }
            }
            val resp = JSONObject(NativeEngine.nativeLoadProjectSr6(tmp.absolutePath))
            val ok = resp.optBoolean("ok", false)
            val msg = resp.optString("message", "Project load finished.")
            val settingsObj = resp.optJSONObject("settings")
            runOnUiThread {
                if (ok && settingsObj != null) {
                    applyProjectSettingsJson(settingsObj)
                }
                glView.requestRender()
                refreshSceneUi()
                toast(msg, long = true)
            }
        }
    }

    private val saveSr6Launcher = registerForActivityResult(ActivityResultContracts.CreateDocument("application/octet-stream")) { uri: Uri? ->
        if (uri == null) return@registerForActivityResult
        val settingsJson = captureProjectSettingsJson().toString()
        bgExecutor.execute {
            val tmp = File(cacheDir, "save_project.sr6")
            val msg = NativeEngine.nativeSaveProjectSr6(tmp.absolutePath, settingsJson)
            if (!msg.startsWith("Error:") && tmp.exists()) {
                contentResolver.openOutputStream(uri)?.use { out -> tmp.inputStream().use { it.copyTo(out) } }
            }
            runOnUiThread { toast(msg, long = true) }
        }
    }

    private val saveSelStlLauncher = registerForActivityResult(ActivityResultContracts.CreateDocument("model/stl")) { uri: Uri? ->
        if (uri == null) return@registerForActivityResult
        val incSup = pendingSelectedIncludeSupports
        bgExecutor.execute {
            val tmp = File(cacheDir, "save_selected.stl")
            val msg = NativeEngine.nativeExportSelectedStl(tmp.absolutePath, incSup)
            if (!msg.startsWith("Error:") && tmp.exists()) {
                contentResolver.openOutputStream(uri)?.use { out -> tmp.inputStream().use { it.copyTo(out) } }
            }
            runOnUiThread { toast(msg, long = true) }
        }
    }

    private val saveSelObjLauncher = registerForActivityResult(ActivityResultContracts.CreateDocument("text/plain")) { uri: Uri? ->
        if (uri == null) return@registerForActivityResult
        val incSup = pendingSelectedIncludeSupports
        bgExecutor.execute {
            val tmp = File(cacheDir, "save_selected.obj")
            val msg = NativeEngine.nativeExportSelectedObj(tmp.absolutePath, incSup)
            if (!msg.startsWith("Error:") && tmp.exists()) {
                contentResolver.openOutputStream(uri)?.use { out -> tmp.inputStream().use { it.copyTo(out) } }
            }
            runOnUiThread { toast(msg, long = true) }
        }
    }

    private val importLauncher = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri == null) return@registerForActivityResult
        bgExecutor.execute {
            val ext = if (uri.toString().lowercase(Locale.US).contains(".obj")) ".obj" else ".stl"
            val tmp = File(cacheDir, "imported_model$ext")
            contentResolver.openInputStream(uri)?.use { input ->
                tmp.outputStream().use { output -> input.copyTo(output) }
            }
            val msg = NativeEngine.nativeImportModel(tmp.absolutePath)
            runOnUiThread {
                glView.requestRender()
                refreshSceneUi()
                toast(msg, long = true)
            }
        }
    }

    private val saveStlLauncher = registerForActivityResult(ActivityResultContracts.CreateDocument("model/stl")) { uri: Uri? ->
        if (uri == null) return@registerForActivityResult
        bgExecutor.execute {
            val tmp = File(cacheDir, "save_export.stl")
            val msg = NativeEngine.nativeExportStl(tmp.absolutePath)
            if (!msg.startsWith("Error:") && tmp.exists()) {
                contentResolver.openOutputStream(uri)?.use { out -> tmp.inputStream().use { it.copyTo(out) } }
            }
            runOnUiThread { toast(msg, long = true) }
        }
    }

    private val saveObjLauncher = registerForActivityResult(ActivityResultContracts.CreateDocument("text/plain")) { uri: Uri? ->
        if (uri == null) return@registerForActivityResult
        bgExecutor.execute {
            val tmp = File(cacheDir, "save_export.obj")
            val msg = NativeEngine.nativeExportObj(tmp.absolutePath)
            if (!msg.startsWith("Error:") && tmp.exists()) {
                contentResolver.openOutputStream(uri)?.use { out -> tmp.inputStream().use { it.copyTo(out) } }
            }
            runOnUiThread { toast(msg, long = true) }
        }
    }

    private val saveCxdlpLauncher = registerForActivityResult(ActivityResultContracts.CreateDocument("application/octet-stream")) { uri: Uri? ->
        val src = pendingSliceFile
        pendingSliceFile = null
        if (uri != null && src != null && src.exists()) {
            bgExecutor.execute {
                try {
                    contentResolver.openOutputStream(uri)?.use { out -> src.inputStream().use { it.copyTo(out) } }
                    runOnUiThread { toast("Saved .cxdlpv4! Open in SandyR6 Companion to beam over WiFi.", long = true) }
                } catch (e: Exception) {
                    runOnUiThread { toast("Save failed: ${e.message}", long = true) }
                }
            }
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.parseColor("#14181F"))
        }

        // 1. Compact Header + Always-Available Quick Actions (Undo / Redo / Delete / Frame / Tool / Shading)
        val topWrap = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.parseColor("#10141A"))
            setPadding(UiKit.dp(this@MainActivity, 8), UiKit.dp(this@MainActivity, 6), UiKit.dp(this@MainActivity, 8), UiKit.dp(this@MainActivity, 6))
        }
        statusBar = TextView(this).apply {
            setTextColor(Color.parseColor("#DDE3EC"))
            textSize = 11.5f
            setTypeface(null, Typeface.BOLD)
            text = "SandyR6 v0.7 Android — Dimensity 7360-Turbo ARM NEON"
        }
        topWrap.addView(statusBar)

        val quickRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, UiKit.dp(this@MainActivity, 4), 0, 0)
        }
        val undoBtn = UiKit.makeBtn(this, "Undo", "#252E3A") { runNative { NativeEngine.nativeUndo() } }
        val redoBtn = UiKit.makeBtn(this, "Redo", "#252E3A") { runNative { NativeEngine.nativeRedo() } }
        val delBtn = UiKit.makeBtn(this, "Delete", "#8A2C2C") { deleteSelectedObject() }
        val frameBtn = UiKit.makeBtn(this, "Frame", "#252E3A") { runNative { NativeEngine.nativeFrameAll() } }
        toolBtn = UiKit.makeBtn(this, "Orbit", "#2F5D8C") { cycleTouchTool() }
        shadeBtn = UiKit.makeBtn(this, "Flat", "#3B4657") { cycleShadingMode() }
        listOf(undoBtn, redoBtn, delBtn, frameBtn, toolBtn, shadeBtn).forEachIndexed { idx, b ->
            quickRow.addView(b, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply {
                if (idx > 0) leftMargin = UiKit.dp(this@MainActivity, 4)
            })
        }
        topWrap.addView(quickRow)
        root.addView(topWrap)

        // 2. Persistent OpenGL ES 3.2 Native 3D Viewport
        glView = ViewportGLView(this) { refreshSceneUi() }
        root.addView(glView, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1.15f))

        // 3. Toggleable Expandable Drawer Panel (collapsed by default for full-screen 3D viewport!)
        drawerFrame = FrameLayout(this).apply {
            setBackgroundColor(Color.parseColor("#161B23"))
            setPadding(UiKit.dp(this@MainActivity, 8), UiKit.dp(this@MainActivity, 2), UiKit.dp(this@MainActivity, 8), UiKit.dp(this@MainActivity, 4))
            visibility = View.GONE
        }

        // Instantiate modular tab controllers (Supports blend snapshot shared with Exposure & Strength!)
        supportsCtrl = SupportsTabController(
            ctx = this,
            onRunAsync = ::runNativeMsg,
            onSetTouchTool = { t -> setTouchTool(t) },
            onOverhangChanged = { on, deg -> runNative { NativeEngine.nativeSetOverhangOverlay(on, deg) } },
            onMotionSynced = { lH, lS, loff ->
                estimateCtrl.syncMotion(lH, lS, loff)
                sliceLiftHEd.setText(String.format(Locale.US, "%.1f", lH))
                sliceLiftSpdEd.setText(String.format(Locale.US, "%.0f", lS))
                sliceLoffEd.setText(String.format(Locale.US, "%.1f", loff))
            }
        )
        estimateCtrl = EstimateTabController(this, ::runNativeMsg, { supportsCtrl.blendSnapshot() }) { lh, exp, bExp, bL, loff, lH, lS ->
            sliceLayerHEd.setText(String.format(Locale.US, "%.2f", lh))
            sliceExpEd.setText(String.format(Locale.US, "%.2f", exp))
            sliceBotExpEd.setText(String.format(Locale.US, "%.1f", bExp))
            sliceBotLayersEd.setText(bL.toString())
            sliceLoffEd.setText(String.format(Locale.US, "%.1f", loff))
            sliceLiftHEd.setText(String.format(Locale.US, "%.1f", lH))
            sliceLiftSpdEd.setText(String.format(Locale.US, "%.0f", lS))
        }
        strengthCtrl = StrengthTabController(this, ::runNativeMsg) { supportsCtrl.blendSnapshot() }
        cureCtrl = CureTimeTabController(this, ::runNativeMsg) { supportsCtrl.blendSnapshot() }
        lateinit var resinLabCtrl: ResinLabTabController
        uvSimCtrl = UvSimTabController(
            this,
            ::runNativeMsg,
            onSyncToPostCureDiy = { uvMw, tt ->
                cureCtrl.applyDiyUvFromSimulator(uvMw, tt)
                resinLabCtrl.selectSub(3) // Post-Cure tab
            },
            onPushToExposure = { uvMw ->
                estimateCtrl.applyUvFromSimulator(uvMw)
                resinLabCtrl.selectSub(1) // Exposure tab
            }
        )
        resinLabCtrl = ResinLabTabController(
            this,
            supportsCtrl.buildAntiSnapView(),
            estimateCtrl.buildExposureView(),
            strengthCtrl.buildView(),
            cureCtrl.buildView(),
            uvSimCtrl.buildView()
        )

        tabViews.addAll(listOf(
            buildSceneTab(),
            buildCreateTab(),
            buildTransformTab(),
            buildMorphsTab(),
            supportsCtrl.buildSupportsPlacementView(),
            estimateCtrl.buildPrintEstimateView(),
            resinLabCtrl.buildView(),
            buildSliceTab()
        ))
        for (v in tabViews) {
            v.visibility = View.GONE
            drawerFrame.addView(v, FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT
            ))
        }
        root.addView(drawerFrame, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1.0f))

        // 4. Bottom Toggleable Tab Strip (tap to expand drawer, tap active tab again or Hide to collapse!)
        val tabBarWrap = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setBackgroundColor(Color.parseColor("#10141A"))
            setPadding(UiKit.dp(this@MainActivity, 4), UiKit.dp(this@MainActivity, 5), UiKit.dp(this@MainActivity, 4), UiKit.dp(this@MainActivity, 6))
        }
        drawerCloseBtn = UiKit.makeBtn(this, "3D ▾", "#2B323D") { toggleTab(-1) }.apply {
            visibility = View.GONE
        }
        tabBarWrap.addView(drawerCloseBtn, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { rightMargin = UiKit.dp(this@MainActivity, 4) })

        val tabScroll = HorizontalScrollView(this).apply { isHorizontalScrollBarEnabled = false }
        val tabRow = LinearLayout(this).apply { orientation = LinearLayout.HORIZONTAL }
        val titles = listOf("Scene", "Create", "Transform", "Morphs", "Supports", "Print Est.", "Resin Lab", "Slice")
        titles.forEachIndexed { idx, label ->
            val b = UiKit.makeBtn(this, label, "#232A35") { toggleTab(idx) }
            tabButtons.add(b)
            tabRow.addView(b, LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                setMargins(UiKit.dp(this@MainActivity, 3), 0, UiKit.dp(this@MainActivity, 3), 0)
            })
        }
        tabScroll.addView(tabRow)
        tabBarWrap.addView(tabScroll, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        root.addView(tabBarWrap)

        setContentView(root)
        refreshSceneUi()
    }

    // --- Tab Builders ---

    private fun buildSceneTab(): View {
        val scroll = ScrollView(this)
        val col = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }

        val ioCard = UiKit.makeCard(this, "Project (.sr6), File I/O, Selection, Clipboard & Delete")
        ioCard.addView(UiKit.makeRow(this, 0,
            UiKit.makeBtn(this, "Open .sr6", "#5B3CA6") { openSr6Launcher.launch(arrayOf("*/*")) },
            UiKit.makeBtn(this, "Save .sr6", "#5B3CA6") { saveSr6Launcher.launch("sandyr6_project.sr6") },
            UiKit.makeBtn(this, "Import STL/OBJ", "#2C6AA0") { importLauncher.launch(arrayOf("*/*")) }
        ))
        ioCard.addView(UiKit.makeRow(this, 5,
            UiKit.makeBtn(this, "Save STL", "#2B7A4B") { saveStlLauncher.launch("sandyr6_v0.7.stl") },
            UiKit.makeBtn(this, "Save OBJ", "#2B7A4B") { saveObjLauncher.launch("sandyr6_v0.7.obj") },
            UiKit.makeBtn(this, "Save Sel STL", "#256666") { promptExportSelected(asObj = false) },
            UiKit.makeBtn(this, "Save Sel OBJ", "#256666") { promptExportSelected(asObj = true) }
        ))
        ioCard.addView(UiKit.makeRow(this, 5,
            UiKit.makeBtn(this, "Copy", "#293240") { runNative { NativeEngine.nativeCopy() }; toast("Copied selection.") },
            UiKit.makeBtn(this, "Cut", "#293240") { runNative { NativeEngine.nativeCut() }; toast("Cut selection.") },
            UiKit.makeBtn(this, "Paste", "#293240") { runNative { NativeEngine.nativePaste(false) } },
            UiKit.makeBtn(this, "Dup", "#293240") { runNative { NativeEngine.nativeDuplicateSelected() } }
        ))
        ioCard.addView(UiKit.makeRow(this, 5,
            UiKit.makeBtn(this, "Select All", "#293240") { runNative { NativeEngine.nativeSelectAll() } },
            UiKit.makeBtn(this, "Deselect", "#293240") { runNative { NativeEngine.nativeClearSelection() } },
            UiKit.makeBtn(this, "Delete Sel", "#8A2C2C") { deleteSelectedObject() },
            UiKit.makeBtn(this, "Clear All", "#6B1D1D") { confirmClearScene() }
        ))
        col.addView(ioCard)

        val autoCard = UiKit.makeCard(this, "Auto Copy & Camera Presets")
        val spacingEd = UiKit.makeNumEdit(this, "3.0")
        val countEd = UiKit.makeNumEdit(this, "3", decimal = false)
        val colsEd = UiKit.makeNumEdit(this, "2", decimal = false)
        val rowsEd = UiKit.makeNumEdit(this, "2", decimal = false)
        autoCard.addView(UiKit.makeRow(this, 0,
            UiKit.makeLabeled(this, "Gap (mm)", spacingEd),
            UiKit.makeLabeled(this, "Copies", countEd),
            UiKit.makeLabeled(this, "Cols", colsEd),
            UiKit.makeLabeled(this, "Rows", rowsEd)
        ))
        autoCard.addView(UiKit.makeRow(this, 5,
            UiKit.makeBtn(this, "Fill Halot Plate", "#2C5B7C") {
                val gap = spacingEd.text.toString().toFloatOrNull() ?: 3f
                runNativeMsg { NativeEngine.nativeAutoCopy(0, 3, 2, 2, gap) }
            },
            UiKit.makeBtn(this, "Fixed Count", "#2F5D8C") {
                val gap = spacingEd.text.toString().toFloatOrNull() ?: 3f
                val cnt = countEd.text.toString().toIntOrNull() ?: 3
                runNativeMsg { NativeEngine.nativeAutoCopy(1, cnt, 2, 2, gap) }
            },
            UiKit.makeBtn(this, "Custom Grid", "#2F5D8C") {
                val gap = spacingEd.text.toString().toFloatOrNull() ?: 3f
                val c = colsEd.text.toString().toIntOrNull() ?: 2
                val r = rowsEd.text.toString().toIntOrNull() ?: 2
                runNativeMsg { NativeEngine.nativeAutoCopy(2, 3, c, r, gap) }
            }
        ))
        autoCard.addView(UiKit.makeRow(this, 6,
            UiKit.makeBtn(this, "Cam: Iso", "#344154") { runNative { NativeEngine.nativeSetCameraPreset(0) } },
            UiKit.makeBtn(this, "Front", "#344154") { runNative { NativeEngine.nativeSetCameraPreset(1) } },
            UiKit.makeBtn(this, "Right", "#344154") { runNative { NativeEngine.nativeSetCameraPreset(2) } },
            UiKit.makeBtn(this, "Top", "#344154") { runNative { NativeEngine.nativeSetCameraPreset(3) } }
        ))
        col.addView(autoCard)

        val outCard = UiKit.makeCard(this, "Scene Outliner (Tap: Sel | Hold: Multi | ↑↓ Move | Groups)")
        outCard.addView(UiKit.makeRow(this, 6,
            UiKit.makeBtn(this, "Group Sel", "#2B5D8C") {
                val gid = NativeEngine.nativeGroupSelected("")
                glView.requestRender()
                refreshSceneUi()
                toast(if (gid > 0L) "Grouped selected objects." else "Select one or more objects first.")
            },
            UiKit.makeBtn(this, "Ungroup Sel", "#3B4657") {
                val ok = NativeEngine.nativeUngroupSelected()
                glView.requestRender()
                refreshSceneUi()
                toast(if (ok) "Ungrouped selected items." else "Selection is not in a group.")
            }
        ))
        outlinerContainer = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        outCard.addView(outlinerContainer)
        col.addView(outCard)

        scroll.addView(col)
        return scroll
    }

    private fun buildCreateTab(): View {
        val scroll = ScrollView(this)
        val col = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }

        val primCard = UiKit.makeCard(this, "Create Parametric 3D Primitive (Exact mm)")
        val xEd = UiKit.makeNumEdit(this, "30")
        val yEd = UiKit.makeNumEdit(this, "30")
        val zEd = UiKit.makeNumEdit(this, "30")
        primCard.addView(UiKit.makeRow(this, 0,
            UiKit.makeLabeled(this, "Size X (mm)", xEd),
            UiKit.makeLabeled(this, "Size Y (mm)", yEd),
            UiKit.makeLabeled(this, "Size Z (mm)", zEd)
        ))
        fun addPrim(kind: Int) {
            val x = xEd.text.toString().toFloatOrNull() ?: 30f
            val y = yEd.text.toString().toFloatOrNull() ?: 30f
            val z = zEd.text.toString().toFloatOrNull() ?: 30f
            runNative { NativeEngine.nativeAddPrimitive(kind, x, y, z) }
        }
        primCard.addView(UiKit.makeRow(this, 6,
            UiKit.makeBtn(this, "+Box", "#2C5B7C") { addPrim(0) },
            UiKit.makeBtn(this, "+Cylinder", "#2C5B7C") { addPrim(1) },
            UiKit.makeBtn(this, "+Cone", "#2C5B7C") { addPrim(2) },
            UiKit.makeBtn(this, "+Sphere", "#2C5B7C") { addPrim(3) }
        ))
        primCard.addView(UiKit.makeRow(this, 5,
            UiKit.makeBtn(this, "+Torus", "#2C5B7C") { addPrim(4) },
            UiKit.makeBtn(this, "+Tube", "#2C5B7C") { addPrim(5) },
            UiKit.makeBtn(this, "+Plate", "#2C5B7C") { addPrim(6) }
        ))
        col.addView(primCard)

        val csgCard = UiKit.makeCard(this, "CSG Booleans (Primary [A] vs Secondary [B])")
        csgCard.addView(TextView(this).apply {
            text = "Tip: Select Primary [A] and tap [B] on a second object in Scene Outliner (or use Multi touch tool)."
            textSize = 11f
            setTextColor(Color.parseColor("#9EB0C6"))
        })
        csgCard.addView(UiKit.makeRow(this, 5,
            UiKit.makeBtn(this, "Union (A + B)", "#2B7A4B") { runNativeMsg { NativeEngine.nativeCsgBoolean(0) } },
            UiKit.makeBtn(this, "Subtract (A - B)", "#8A4B2C") { runNativeMsg { NativeEngine.nativeCsgBoolean(1) } },
            UiKit.makeBtn(this, "Intersect (A & B)", "#5C4B7A") { runNativeMsg { NativeEngine.nativeCsgBoolean(2) } }
        ))
        col.addView(csgCard)

        scroll.addView(col)
        return scroll
    }

    private fun buildTransformTab(): View {
        val scroll = ScrollView(this)
        val col = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }

        val trsCard = UiKit.makeCard(this, "Exact Position, Rotation & Scale")
        posXEd = UiKit.makeNumEdit(this, "0"); posYEd = UiKit.makeNumEdit(this, "0"); posZEd = UiKit.makeNumEdit(this, "0")
        rotXEd = UiKit.makeNumEdit(this, "0"); rotYEd = UiKit.makeNumEdit(this, "0"); rotZEd = UiKit.makeNumEdit(this, "0")
        sclXEd = UiKit.makeNumEdit(this, "1"); sclYEd = UiKit.makeNumEdit(this, "1"); sclZEd = UiKit.makeNumEdit(this, "1")

        trsCard.addView(UiKit.makeRow(this, 0,
            UiKit.makeLabeled(this, "Pos X (mm)", posXEd),
            UiKit.makeLabeled(this, "Pos Y (mm)", posYEd),
            UiKit.makeLabeled(this, "Pos Z (mm)", posZEd)
        ))
        trsCard.addView(UiKit.makeRow(this, 4,
            UiKit.makeLabeled(this, "Rot X (°)", rotXEd),
            UiKit.makeLabeled(this, "Rot Y (°)", rotYEd),
            UiKit.makeLabeled(this, "Rot Z (°)", rotZEd)
        ))
        trsCard.addView(UiKit.makeRow(this, 4,
            UiKit.makeLabeled(this, "Scale X", sclXEd),
            UiKit.makeLabeled(this, "Scale Y", sclYEd),
            UiKit.makeLabeled(this, "Scale Z", sclZEd)
        ))
        trsCard.addView(UiKit.makeRow(this, 6,
            UiKit.makeBtn(this, "Apply TRS", "#2B7A4B") {
                val px = posXEd.text.toString().toFloatOrNull() ?: 0f
                val py = posYEd.text.toString().toFloatOrNull() ?: 0f
                val pz = posZEd.text.toString().toFloatOrNull() ?: 0f
                val rx = rotXEd.text.toString().toFloatOrNull() ?: 0f
                val ry = rotYEd.text.toString().toFloatOrNull() ?: 0f
                val rz = rotZEd.text.toString().toFloatOrNull() ?: 0f
                val sx = sclXEd.text.toString().toFloatOrNull() ?: 1f
                val sy = sclYEd.text.toString().toFloatOrNull() ?: 1f
                val sz = sclZEd.text.toString().toFloatOrNull() ?: 1f
                runNative { NativeEngine.nativeSetSelectedTransform(px, py, pz, rx, ry, rz, sx, sy, sz) }
            },
            UiKit.makeBtn(this, "Drop Z=0", "#2C5B7C") { runNativeMsg { NativeEngine.nativeDropSelectedToBed(true) } },
            UiKit.makeBtn(this, "Fit Halot R6", "#5C4B7A") { runNativeMsg { NativeEngine.nativeFitSelectedToHalotR6() } }
        ))
        col.addView(trsCard)

        val sizeCard = UiKit.makeCard(this, "Resize to Exact Millimeters & Mesh Cleanup")
        sizeAxisSp = UiKit.makeSpinner(this, UiKit.AXIS_NAMES, 2)
        sizeTargetEd = UiKit.makeNumEdit(this, "40.0")
        sizeUniformCb = UiKit.makeCheck(this, "Uniform", true)
        sizeCard.addView(UiKit.makeRow(this, 0,
            UiKit.makeLabeled(this, "Axis", sizeAxisSp),
            UiKit.makeLabeled(this, "Target (mm)", sizeTargetEd),
            sizeUniformCb
        ))
        sizeCard.addView(UiKit.makeRow(this, 5,
            UiKit.makeBtn(this, "Scale to Exact mm", "#2F5D8C") {
                val ax = sizeAxisSp.selectedItemPosition
                val mm = sizeTargetEd.text.toString().toFloatOrNull() ?: 30f
                val uni = sizeUniformCb.isChecked
                runNative { NativeEngine.nativeResizeSelectedMm(ax, mm, uni) }
            },
            UiKit.makeBtn(this, "Bake Transform", "#344154") { runNativeMsg { NativeEngine.nativeApplyTransformSelected() } }
        ))
        sizeCard.addView(UiKit.makeRow(this, 5,
            UiKit.makeBtn(this, "Mirror X", "#293240") { runNativeMsg { NativeEngine.nativeApplyModifier(12, 0, 0f, 0f) } },
            UiKit.makeBtn(this, "Mirror Y", "#293240") { runNativeMsg { NativeEngine.nativeApplyModifier(12, 1, 0f, 0f) } },
            UiKit.makeBtn(this, "Flip Norm", "#293240") { runNativeMsg { NativeEngine.nativeApplyModifier(13, 2, 0f, 0f) } },
            UiKit.makeBtn(this, "Repair", "#2B7A4B") { runNativeMsg { NativeEngine.nativeApplyModifier(14, 2, 0f, 0f) } }
        ))
        col.addView(sizeCard)

        scroll.addView(col)
        return scroll
    }

    private fun buildMorphsTab(): View {
        val scroll = ScrollView(this)
        val col = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }

        val morphCard = UiKit.makeCard(this, "Sculpting, Deformers & Hollowing (ARM NEON)")
        val axisSp = UiKit.makeSpinner(this, UiKit.AXIS_NAMES, 2)
        val strengthEd = UiKit.makeNumEdit(this, "0.45")
        val angleEd = UiKit.makeNumEdit(this, "60")
        morphCard.addView(UiKit.makeRow(this, 0,
            UiKit.makeLabeled(this, "Deform Axis", axisSp),
            UiKit.makeLabeled(this, "Factor / Strength", strengthEd),
            UiKit.makeLabeled(this, "Angle (°)", angleEd)
        ))
        fun ax() = axisSp.selectedItemPosition
        fun fac() = strengthEd.text.toString().toFloatOrNull() ?: 0.45f
        fun ang() = angleEd.text.toString().toFloatOrNull() ?: 60f

        morphCard.addView(UiKit.makeRow(this, 6,
            UiKit.makeBtn(this, "Subdivide 1->4", "#2C5B7C") { runNativeMsg { NativeEngine.nativeApplyModifier(0, ax(), 0f, 0f) } },
            UiKit.makeBtn(this, "Taper", "#2F5D8C") { runNativeMsg { NativeEngine.nativeApplyModifier(1, ax(), fac(), 0f) } },
            UiKit.makeBtn(this, "Twist (°)", "#2F5D8C") { runNativeMsg { NativeEngine.nativeApplyModifier(2, ax(), ang(), 0f) } },
            UiKit.makeBtn(this, "Bend (°)", "#2F5D8C") { runNativeMsg { NativeEngine.nativeApplyModifier(3, ax(), ang(), 0f) } }
        ))
        morphCard.addView(UiKit.makeRow(this, 5,
            UiKit.makeBtn(this, "Bulge/Pinch", "#5C4B7A") { runNativeMsg { NativeEngine.nativeApplyModifier(4, ax(), fac(), 0f) } },
            UiKit.makeBtn(this, "Spherize", "#5C4B7A") { runNativeMsg { NativeEngine.nativeApplyModifier(5, ax(), fac(), 0f) } },
            UiKit.makeBtn(this, "Shear/Skew", "#5C4B7A") { runNativeMsg { NativeEngine.nativeApplyModifier(6, ax(), fac(), 0f) } },
            UiKit.makeBtn(this, "Smooth x2", "#3B6E5C") { runNativeMsg { NativeEngine.nativeApplyModifier(10, ax(), 2f, 0f) } }
        ))

        val wallEd = UiKit.makeNumEdit(this, "2.0")
        val ampEd = UiKit.makeNumEdit(this, "1.2")
        val freqEd = UiKit.makeNumEdit(this, "0.35")
        morphCard.addView(UiKit.makeRow(this, 6,
            UiKit.makeLabeled(this, "Wall/Off (mm)", wallEd),
            UiKit.makeLabeled(this, "Wave Amp (mm)", ampEd),
            UiKit.makeLabeled(this, "Wave Freq", freqEd)
        ))
        morphCard.addView(UiKit.makeRow(this, 5,
            UiKit.makeBtn(this, "Hollow Shell", "#2B7A4B") {
                val w = wallEd.text.toString().toFloatOrNull() ?: 2.0f
                runNativeMsg { NativeEngine.nativeApplyModifier(7, ax(), w, 0f) }
            },
            UiKit.makeBtn(this, "Normal Offset", "#293240") {
                val d = wallEd.text.toString().toFloatOrNull() ?: 1.0f
                runNativeMsg { NativeEngine.nativeApplyModifier(11, ax(), d, 0f) }
            },
            UiKit.makeBtn(this, "Fluted Wave", "#4A4E69") {
                val a = ampEd.text.toString().toFloatOrNull() ?: 1.2f
                val f = freqEd.text.toString().toFloatOrNull() ?: 0.35f
                runNativeMsg { NativeEngine.nativeApplyModifier(8, ax(), a, f) }
            },
            UiKit.makeBtn(this, "3D Noise", "#4A4E69") {
                val a = ampEd.text.toString().toFloatOrNull() ?: 1.2f
                val f = freqEd.text.toString().toFloatOrNull() ?: 0.35f
                runNativeMsg { NativeEngine.nativeApplyModifier(15, ax(), a, f) }
            }
        ))
        col.addView(morphCard)

        val arrCard = UiKit.makeCard(this, "Radial Polar Array & Planar Cut")
        val radCntEd = UiKit.makeNumEdit(this, "6", decimal = false)
        val radREd = UiKit.makeNumEdit(this, "15.0")
        val cutPosEd = UiKit.makeNumEdit(this, "10.0")
        arrCard.addView(UiKit.makeRow(this, 0,
            UiKit.makeLabeled(this, "Array Count", radCntEd),
            UiKit.makeLabeled(this, "Radius (mm)", radREd),
            UiKit.makeLabeled(this, "Cut Plane (mm)", cutPosEd)
        ))
        arrCard.addView(UiKit.makeRow(this, 5,
            UiKit.makeBtn(this, "Radial Array", "#2C5B7C") {
                val c = radCntEd.text.toString().toFloatOrNull() ?: 6f
                val r = radREd.text.toString().toFloatOrNull() ?: 15f
                runNativeMsg { NativeEngine.nativeApplyModifier(9, ax(), c, r) }
            },
            UiKit.makeBtn(this, "Cut Keep >=", "#7A4B2B") {
                val p = cutPosEd.text.toString().toFloatOrNull() ?: 10f
                runNativeMsg { NativeEngine.nativeApplyModifier(16, ax(), p, 1f) }
            },
            UiKit.makeBtn(this, "Cut Keep <=", "#7A4B2B") {
                val p = cutPosEd.text.toString().toFloatOrNull() ?: 10f
                runNativeMsg { NativeEngine.nativeApplyModifier(16, ax(), p, -1f) }
            }
        ))
        col.addView(arrCard)

        scroll.addView(col)
        return scroll
    }

    private fun buildSliceTab(): View {
        val scroll = ScrollView(this)
        val col = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }

        val card = UiKit.makeCard(this, "Creality Halot R6 Slicer (.cxdlpv4 — 1620 x 2560)")
        sliceLayerHEd = UiKit.makeNumEdit(this, "0.05")
        sliceExpEd = UiKit.makeNumEdit(this, "2.0")
        sliceBotExpEd = UiKit.makeNumEdit(this, "25.0")
        sliceBotLayersEd = UiKit.makeNumEdit(this, "4", decimal = false)
        sliceLoffEd = UiKit.makeNumEdit(this, "1.5")
        sliceLiftHEd = UiKit.makeNumEdit(this, "5.5")
        sliceLiftSpdEd = UiKit.makeNumEdit(this, "110")

        card.addView(UiKit.makeRow(this, 0,
            UiKit.makeLabeled(this, "Layer (mm)", sliceLayerHEd),
            UiKit.makeLabeled(this, "Normal Exp (s)", sliceExpEd),
            UiKit.makeLabeled(this, "Bot Exp (s)", sliceBotExpEd)
        ))
        card.addView(UiKit.makeRow(this, 4,
            UiKit.makeLabeled(this, "Bot Layers", sliceBotLayersEd),
            UiKit.makeLabeled(this, "Light-Off (s)", sliceLoffEd),
            UiKit.makeLabeled(this, "Lift (mm)", sliceLiftHEd),
            UiKit.makeLabeled(this, "Lift (mm/m)", sliceLiftSpdEd)
        ))
        card.addView(UiKit.makeRow(this, 6,
            UiKit.makeBtn(this, "Slice & Save .cxdlpv4...", "#7A4B2B") { sliceAndExportHalot() }
        ))
        sliceResultBox = UiKit.makeResultBox(this, "Ready to slice visible scene to Creality Halot R6 .cxdlpv4 (open saved file in SandyR6 Companion Android to upload over WiFi).")
        card.addView(sliceResultBox, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { topMargin = UiKit.dp(this@MainActivity, 6) })
        col.addView(card)

        scroll.addView(col)
        return scroll
    }

    // --- Drawer Toggle & State Sync ---

    private fun toggleTab(idx: Int) {
        val next = if (idx == activeTabIdx) -1 else idx
        activeTabIdx = next
        if (next < 0) {
            drawerFrame.visibility = View.GONE
            drawerCloseBtn.visibility = View.GONE
        } else {
            drawerFrame.visibility = View.VISIBLE
            drawerCloseBtn.visibility = View.VISIBLE
            for (i in tabViews.indices) {
                tabViews[i].visibility = if (i == next) View.VISIBLE else View.GONE
            }
            if (next == 5) estimateCtrl.refreshEstimate()
        }
        tabButtons.forEachIndexed { i, b ->
            b.background = UiKit.roundBg(this, if (i == activeTabIdx) "#2F5D8C" else "#232A35")
            b.setTextColor(if (i == activeTabIdx) Color.WHITE else Color.parseColor("#AEBBD0"))
        }
    }

    private fun cycleTouchTool() {
        val next = when (glView.activeTool) {
            ViewportGLView.TouchTool.OrbitSelect -> ViewportGLView.TouchTool.MultiSelect
            ViewportGLView.TouchTool.MultiSelect -> ViewportGLView.TouchTool.AddSupport
            ViewportGLView.TouchTool.AddSupport -> ViewportGLView.TouchTool.DeleteSupport
            ViewportGLView.TouchTool.DeleteSupport -> ViewportGLView.TouchTool.OrbitSelect
        }
        setTouchTool(next)
    }

    private fun setTouchTool(t: ViewportGLView.TouchTool) {
        glView.activeTool = t
        val (lbl, bg) = when (t) {
            ViewportGLView.TouchTool.OrbitSelect -> "Orbit" to "#2F5D8C"
            ViewportGLView.TouchTool.MultiSelect -> "Multi" to "#5C4B7A"
            ViewportGLView.TouchTool.AddSupport -> "+Pin" to "#2B7A4B"
            ViewportGLView.TouchTool.DeleteSupport -> "-Pin" to "#8A4B2C"
        }
        toolBtn.text = lbl
        toolBtn.background = UiKit.roundBg(this, bg)
        toast("Touch tool: $lbl")
    }

    private fun cycleShadingMode() {
        shadingModeIdx = (shadingModeIdx + 1) % 4
        val labels = arrayOf("Flat", "Smooth", "X-Ray", "Norm")
        shadeBtn.text = labels[shadingModeIdx]
        val m = shadingModeIdx
        runNative { NativeEngine.nativeSetShadingMode(m) }
    }

    private fun deleteSelectedObject() {
        runNative {
            val ok = NativeEngine.nativeDeleteSelected()
            runOnUiThread {
                toast(if (ok) "Deleted selected object(s) (Undo available)." else "Nothing selected to delete.")
            }
        }
    }

    private fun confirmClearScene() {
        AlertDialog.Builder(this)
            .setTitle("Clear Entire Scene?")
            .setMessage("Remove all objects from the scene? (You can still Undo.)")
            .setPositiveButton("Clear All") { _, _ -> runNative { NativeEngine.nativeClearScene() } }
            .setNegativeButton("Cancel", null)
            .show()
    }

    private fun sliceAndExportHalot() {
        val lh = sliceLayerHEd.text.toString().toFloatOrNull() ?: 0.05f
        val exp = sliceExpEd.text.toString().toFloatOrNull() ?: 2.0f
        val bExp = sliceBotExpEd.text.toString().toFloatOrNull() ?: 25.0f
        val bL = sliceBotLayersEd.text.toString().toIntOrNull() ?: 4
        val loff = sliceLoffEd.text.toString().toFloatOrNull() ?: 1.5f
        val liftH = sliceLiftHEd.text.toString().toFloatOrNull() ?: 5.5f
        val liftS = sliceLiftSpdEd.text.toString().toFloatOrNull() ?: 110f

        sliceResultBox.text = "Slicing visible models for Creality Halot R6 (NEON + OpenMP)..."
        bgExecutor.execute {
            val tmp = File(cacheDir, "halot_r6_v0.7.cxdlpv4")
            val msg = NativeEngine.nativeSliceHalotR6Full(tmp.absolutePath, lh, exp, bExp, bL, loff, liftH, liftS)
            runOnUiThread {
                sliceResultBox.text = msg
                refreshSceneUi()
                if (!msg.startsWith("Error:") && tmp.exists()) {
                    pendingSliceFile = tmp
                    saveCxdlpLauncher.launch("sandyr6_halot_r6.cxdlpv4")
                } else {
                    toast(msg, long = true)
                }
            }
        }
    }

    private fun runNative(action: () -> Unit) {
        glView.queueEvent {
            action()
            runOnUiThread {
                glView.requestRender()
                refreshSceneUi()
            }
        }
    }

    private fun runNativeMsg(action: () -> String) {
        bgExecutor.execute {
            val msg = action()
            runOnUiThread {
                glView.requestRender()
                refreshSceneUi()
                toast(msg)
            }
        }
    }

    private fun refreshSceneUi() {
        statusBar.text = NativeEngine.nativeGetStatusSummary()
        val json = try { JSONObject(NativeEngine.nativeGetSceneObjectsJson()) } catch (_: Exception) { return }
        val arr = json.optJSONArray("objects") ?: return
        val groupsArr = json.optJSONArray("groups")

        outlinerContainer.removeAllViews()
        if (arr.length() == 0) {
            outlinerContainer.addView(TextView(this).apply {
                text = "Scene is empty. Open Create tab or Import STL/OBJ."
                textSize = 11.5f
                setTextColor(Color.parseColor("#8FA1B8"))
            })
            return
        }

        val allObjects = ArrayList<JSONObject>(arr.length())
        for (i in 0 until arr.length()) {
            val o = arr.getJSONObject(i)
            allObjects.add(o)
            if (o.optBoolean("isPrimary", false)) {
                posXEd.setText(String.format(Locale.US, "%.2f", o.optDouble("posX")))
                posYEd.setText(String.format(Locale.US, "%.2f", o.optDouble("posY")))
                posZEd.setText(String.format(Locale.US, "%.2f", o.optDouble("posZ")))
                rotXEd.setText(String.format(Locale.US, "%.1f", o.optDouble("rotX")))
                rotYEd.setText(String.format(Locale.US, "%.1f", o.optDouble("rotY")))
                rotZEd.setText(String.format(Locale.US, "%.1f", o.optDouble("rotZ")))
                sclXEd.setText(String.format(Locale.US, "%.2f", o.optDouble("scaleX")))
                sclYEd.setText(String.format(Locale.US, "%.2f", o.optDouble("scaleY")))
                sclZEd.setText(String.format(Locale.US, "%.2f", o.optDouble("scaleZ")))
            }
        }

        fun addObjectRow(o: JSONObject, indentDp: Int) {
            val id = o.optLong("id")
            val name = o.optString("name")
            val tris = o.optInt("tris")
            val vis = o.optBoolean("visible", true)
            val isPri = o.optBoolean("isPrimary", false)
            val isSec = o.optBoolean("isSecondary", false)
            val isSel = o.optBoolean("selected", false)
            val pins = o.optInt("pinCount", 0)

            val rowBg = when {
                isPri -> "#223A54"
                isSec -> "#1D4242"
                isSel -> "#2B3548"
                else -> "#121720"
            }
            val row = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                background = UiKit.roundBg(this@MainActivity, rowBg, "#2D3644")
                setPadding(UiKit.dp(this@MainActivity, 7), UiKit.dp(this@MainActivity, 5), UiKit.dp(this@MainActivity, 5), UiKit.dp(this@MainActivity, 5))
            }
            val tag = when {
                isPri -> "[A] "
                isSec -> "[B] "
                isSel -> "[*] "
                else -> ""
            }
            val pinSuffix = if (pins > 0) " • ${pins}p" else ""
            val lbl = TextView(this).apply {
                text = "$tag$name\n${tris} tris (${String.format(Locale.US, "%.1fx%.1fx%.1f", o.optDouble("sizeX"), o.optDouble("sizeY"), o.optDouble("sizeZ"))} mm$pinSuffix)"
                textSize = 11.2f
                setTextColor(if (vis) Color.parseColor("#E6EDF7") else Color.parseColor("#738194"))
                setOnClickListener { runNative { NativeEngine.nativeSelectObject(id, false) } }
                setOnLongClickListener {
                    runNative { NativeEngine.nativeToggleSelectObject(id) }
                    true
                }
            }
            val btnUp = UiKit.makeBtn(this, "↑", "#2A3342") {
                runNative { NativeEngine.nativeMoveObjectOrder(id, -1) }
            }
            val btnDn = UiKit.makeBtn(this, "↓", "#2A3342") {
                runNative { NativeEngine.nativeMoveObjectOrder(id, +1) }
            }
            val btnB = UiKit.makeBtn(this, "B", if (isSec) "#2A7A7A" else "#293240") {
                runNative { NativeEngine.nativeSelectObject(id, true) }
            }
            val btnEye = UiKit.makeBtn(this, if (vis) "On" else "Off", if (vis) "#2B5A42" else "#383F4B") {
                runNative { NativeEngine.nativeToggleVisible(id) }
            }
            val btnDel = UiKit.makeBtn(this, "Del", "#7A2626") {
                runNative { NativeEngine.nativeDeleteObject(id) }
            }
            row.addView(lbl, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
            row.addView(btnUp, LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply { leftMargin = UiKit.dp(this@MainActivity, 2) })
            row.addView(btnDn, LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply { leftMargin = UiKit.dp(this@MainActivity, 2) })
            row.addView(btnB, LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply { leftMargin = UiKit.dp(this@MainActivity, 2) })
            row.addView(btnEye, LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply { leftMargin = UiKit.dp(this@MainActivity, 2) })
            row.addView(btnDel, LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply { leftMargin = UiKit.dp(this@MainActivity, 2) })
            outlinerContainer.addView(row, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply {
                leftMargin = UiKit.dp(this@MainActivity, indentDp)
                bottomMargin = UiKit.dp(this@MainActivity, 4)
            })
        }

        val renderedGroupIds = HashSet<Long>()
        if (groupsArr != null) {
            for (gIdx in 0 until groupsArr.length()) {
                val g = groupsArr.getJSONObject(gIdx)
                val gid = g.optLong("id")
                val gname = g.optString("name")
                val gvis = g.optBoolean("visible", true)
                val gcount = g.optInt("count", 0)
                renderedGroupIds.add(gid)

                val grow = LinearLayout(this).apply {
                    orientation = LinearLayout.HORIZONTAL
                    gravity = Gravity.CENTER_VERTICAL
                    background = UiKit.roundBg(this@MainActivity, "#1A2B42", "#3B6A9C")
                    setPadding(UiKit.dp(this@MainActivity, 7), UiKit.dp(this@MainActivity, 5), UiKit.dp(this@MainActivity, 5), UiKit.dp(this@MainActivity, 5))
                }
                val glbl = TextView(this).apply {
                    text = "▣ $gname ($gcount)"
                    textSize = 11.8f
                    setTypeface(typeface, android.graphics.Typeface.BOLD)
                    setTextColor(if (gvis) Color.parseColor("#93C5FD") else Color.parseColor("#6B7D96"))
                    setOnClickListener { runNative { NativeEngine.nativeSelectGroup(gid, false) } }
                }
                val gUp = UiKit.makeBtn(this, "↑", "#273A54") {
                    runNative { NativeEngine.nativeMoveGroupOrder(gid, -1) }
                }
                val gDn = UiKit.makeBtn(this, "↓", "#273A54") {
                    runNative { NativeEngine.nativeMoveGroupOrder(gid, +1) }
                }
                val gEye = UiKit.makeBtn(this, if (gvis) "On" else "Off", if (gvis) "#2B5A42" else "#383F4B") {
                    runNative { NativeEngine.nativeSetGroupVisible(gid, !gvis) }
                }
                val gUng = UiKit.makeBtn(this, "Ungrp", "#5C3D3D") {
                    runNative { NativeEngine.nativeUngroup(gid) }
                }
                grow.addView(glbl, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
                grow.addView(gUp, LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply { leftMargin = UiKit.dp(this@MainActivity, 2) })
                grow.addView(gDn, LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply { leftMargin = UiKit.dp(this@MainActivity, 2) })
                grow.addView(gEye, LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply { leftMargin = UiKit.dp(this@MainActivity, 2) })
                grow.addView(gUng, LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply { leftMargin = UiKit.dp(this@MainActivity, 2) })
                outlinerContainer.addView(grow, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply {
                    bottomMargin = UiKit.dp(this@MainActivity, 3)
                })

                for (o in allObjects) {
                    if (o.optLong("groupId", 0L) == gid) {
                        addObjectRow(o, 14)
                    }
                }
            }
        }

        for (o in allObjects) {
            val gid = o.optLong("groupId", 0L)
            if (gid == 0L || !renderedGroupIds.contains(gid)) {
                addObjectRow(o, 0)
            }
        }
    }

    private fun captureProjectSettingsJson(): JSONObject {
        val root = JSONObject()
        root.put("format", "sr6")
        root.put("formatVersion", 1)
        root.put("app", "SandyR6-Android")
        root.put("slice", JSONObject().apply {
            put("layerHeightMm", sliceLayerHEd.text.toString().toDoubleOrNull() ?: 0.05)
            put("normalExposureS", sliceExpEd.text.toString().toDoubleOrNull() ?: 2.0)
            put("bottomExposureS", sliceBotExpEd.text.toString().toDoubleOrNull() ?: 25.0)
            put("bottomLayers", sliceBotLayersEd.text.toString().toIntOrNull() ?: 4)
            put("lightOffDelayS", sliceLoffEd.text.toString().toDoubleOrNull() ?: 1.5)
            put("liftHeightMm", sliceLiftHEd.text.toString().toDoubleOrNull() ?: 5.5)
            put("liftSpeedMmM", sliceLiftSpdEd.text.toString().toDoubleOrNull() ?: 110.0)
            put("resinDensityGml", estimateCtrl.densityEd.text.toString().toDoubleOrNull() ?: 1.12)
            put("resinCostPerLiter", estimateCtrl.costEd.text.toString().toDoubleOrNull() ?: 30.0)
        })
        supportsCtrl.writeProjectJson(root)
        estimateCtrl.writeProjectJson(root)
        strengthCtrl.writeProjectJson(root)
        cureCtrl.writeProjectJson(root)
        uvSimCtrl.writeProjectJson(root)
        return root
    }

    private fun applyProjectSettingsJson(root: JSONObject) {
        root.optJSONObject("slice")?.let { s ->
            if (s.has("layerHeightMm")) sliceLayerHEd.setText(String.format(Locale.US, "%.2f", s.optDouble("layerHeightMm", 0.05)))
            if (s.has("normalExposureS")) sliceExpEd.setText(String.format(Locale.US, "%.2f", s.optDouble("normalExposureS", 2.0)))
            if (s.has("bottomExposureS")) sliceBotExpEd.setText(String.format(Locale.US, "%.1f", s.optDouble("bottomExposureS", 25.0)))
            if (s.has("bottomLayers")) sliceBotLayersEd.setText(s.optInt("bottomLayers", 4).toString())
            if (s.has("lightOffDelayS")) sliceLoffEd.setText(String.format(Locale.US, "%.1f", s.optDouble("lightOffDelayS", 1.5)))
            if (s.has("liftHeightMm")) sliceLiftHEd.setText(String.format(Locale.US, "%.1f", s.optDouble("liftHeightMm", 5.5)))
            if (s.has("liftSpeedMmM")) sliceLiftSpdEd.setText(String.format(Locale.US, "%.0f", s.optDouble("liftSpeedMmM", 110.0)))
        }
        supportsCtrl.applyProjectJson(root)
        estimateCtrl.applyProjectJson(root)
        strengthCtrl.applyProjectJson(root)
        cureCtrl.applyProjectJson(root)
        uvSimCtrl.applyProjectJson(root)
    }

    private fun promptExportSelected(asObj: Boolean) {
        val launchExport = { includeSupports: Boolean ->
            pendingSelectedIncludeSupports = includeSupports
            if (asObj) saveSelObjLauncher.launch("sandyr6_selected.obj")
            else saveSelStlLauncher.launch("sandyr6_selected.stl")
        }
        val attached = NativeEngine.nativeCountSelectionAttachedSupports()
        if (attached > 0) {
            AlertDialog.Builder(this)
                .setTitle("Include Attached Supports?")
                .setMessage("Your selection has $attached attached [Supports] mesh${if (attached == 1) "" else "es"}. Include support geometry in the exported ${if (asObj) ".obj" else ".stl"}?")
                .setPositiveButton("Include Supports") { _, _ -> launchExport(true) }
                .setNeutralButton("Models Only") { _, _ -> launchExport(false) }
                .setNegativeButton("Cancel", null)
                .show()
        } else {
            launchExport(false)
        }
    }

    private fun toast(msg: String, long: Boolean = false) {
        Toast.makeText(this, msg, if (long) Toast.LENGTH_LONG else Toast.LENGTH_SHORT).show()
    }

    override fun onResume() { super.onResume(); glView.onResume() }
    override fun onPause() { super.onPause(); glView.onPause() }
}
