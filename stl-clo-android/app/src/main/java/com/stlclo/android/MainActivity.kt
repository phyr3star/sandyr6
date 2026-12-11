package com.stlclo.android

import android.graphics.Color
import android.net.Uri
import android.os.Bundle
import android.view.Gravity
import android.widget.Button
import android.widget.HorizontalScrollView
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import java.io.File
import java.util.concurrent.Executors

class MainActivity : AppCompatActivity() {

    private lateinit var glView: ViewportGLView
    private lateinit var statusBar: TextView
    private val bgExecutor = Executors.newSingleThreadExecutor()

    private val importLauncher = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri == null) return@registerForActivityResult
        bgExecutor.execute {
            val ext = if (uri.toString().lowercase().contains(".obj")) ".obj" else ".stl"
            val tmp = File(cacheDir, "imported_model$ext")
            contentResolver.openInputStream(uri)?.use { input ->
                tmp.outputStream().use { output -> input.copyTo(output) }
            }
            val msg = NativeEngine.nativeImportModel(tmp.absolutePath)
            runOnUiThread {
                glView.requestRender()
                refreshStatus()
                Toast.makeText(this, msg, Toast.LENGTH_LONG).show()
            }
        }
    }

    private val saveStlLauncher = registerForActivityResult(ActivityResultContracts.CreateDocument("model/stl")) { uri: Uri? ->
        if (uri == null) return@registerForActivityResult
        bgExecutor.execute {
            val tmp = File(cacheDir, "save_export.stl")
            val msg = NativeEngine.nativeExportStl(tmp.absolutePath)
            if (!msg.startsWith("Error:") && tmp.exists()) {
                contentResolver.openOutputStream(uri)?.use { out ->
                    tmp.inputStream().use { inp -> inp.copyTo(out) }
                }
            }
            runOnUiThread { Toast.makeText(this, msg, Toast.LENGTH_LONG).show() }
        }
    }

    private val saveObjLauncher = registerForActivityResult(ActivityResultContracts.CreateDocument("text/plain")) { uri: Uri? ->
        if (uri == null) return@registerForActivityResult
        bgExecutor.execute {
            val tmp = File(cacheDir, "save_export.obj")
            val msg = NativeEngine.nativeExportObj(tmp.absolutePath)
            if (!msg.startsWith("Error:") && tmp.exists()) {
                contentResolver.openOutputStream(uri)?.use { out ->
                    tmp.inputStream().use { inp -> inp.copyTo(out) }
                }
            }
            runOnUiThread { Toast.makeText(this, msg, Toast.LENGTH_LONG).show() }
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(Color.parseColor("#1C2026"))
        }

        // Top compact status bar (ARM64 NEON + Halot R6 Print Estimate)
        statusBar = TextView(this).apply {
            setTextColor(Color.parseColor("#DDE3EC"))
            setBackgroundColor(Color.parseColor("#16191E"))
            setPadding(24, 18, 24, 18)
            textSize = 12f
            text = "STL-CLO v0.4 Android (Dimensity 7360-Turbo ARM NEON)"
        }
        root.addView(statusBar)

        // OpenGL ES 3.2 Native 3D Viewport
        glView = ViewportGLView(this) { refreshStatus() }
        root.addView(glView, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f
        ))

        // Bottom scrollable CAD / Slicer toolbar
        val barScroll = HorizontalScrollView(this).apply {
            setBackgroundColor(Color.parseColor("#20252D"))
        }
        val bar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(12, 12, 12, 12)
        }

        fun addBtn(label: String, bgHex: String = "#2B323D", onClick: () -> Unit) {
            val b = Button(this).apply {
                text = label
                isAllCaps = false
                setTextColor(Color.WHITE)
                setBackgroundColor(Color.parseColor(bgHex))
                setPadding(24, 10, 24, 10)
                setOnClickListener { onClick() }
            }
            val lp = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { setMargins(6, 0, 6, 0) }
            bar.addView(b, lp)
        }

        addBtn("Import STL/OBJ") { importLauncher.launch(arrayOf("*/*")) }
        addBtn("+Box") { runNative { NativeEngine.nativeAddPrimitive(0, 30f, 30f, 30f) } }
        addBtn("+Cone") { runNative { NativeEngine.nativeAddPrimitive(2, 24f, 24f, 40f) } }
        addBtn("+Sphere") { runNative { NativeEngine.nativeAddPrimitive(3, 30f, 30f, 30f) } }
        addBtn("Copy") { runNative { NativeEngine.nativeCopy() } }
        addBtn("Paste") { runNative { NativeEngine.nativePaste(false) } }
        addBtn("Auto Copy", "#2C5B7C") { runNativeMsg { NativeEngine.nativeAutoCopyFillPlate(3.0f) } }
        addBtn("Undo") { runNative { NativeEngine.nativeUndo() } }
        addBtn("Subdiv") { runNativeMsg { NativeEngine.nativeApplyModifier(0, 2, 0f, 0f) } }
        addBtn("Bulge") { runNativeMsg { NativeEngine.nativeApplyModifier(4, 2, 0.4f, 0f) } }
        addBtn("Hollow 2mm") { runNativeMsg { NativeEngine.nativeApplyModifier(7, 2, 2.0f, 0f) } }
        addBtn("Multi-Sel", "#4A4E69") {
            glView.activeTool = if (glView.activeTool == ViewportGLView.TouchTool.MultiSelect)
                ViewportGLView.TouchTool.OrbitSelect else ViewportGLView.TouchTool.MultiSelect
            Toast.makeText(this, "Touch tool: ${glView.activeTool}", Toast.LENGTH_SHORT).show()
        }
        addBtn("+Auto Sup", "#2B7A4B") { runNativeMsg { NativeEngine.nativeAutoSupports(-1) } }
        addBtn("Sup->Obj", "#3B6E5C") { runNativeMsg { NativeEngine.nativeCopySupportsStandalone() } }
        addBtn("Merge+Fix", "#2F5D8C") { runNativeMsg { NativeEngine.nativeMergeAndRepairSelected() } }
        addBtn("Manual Sup", "#2C6AA0") {
            glView.activeTool = if (glView.activeTool == ViewportGLView.TouchTool.AddSupport)
                ViewportGLView.TouchTool.OrbitSelect else ViewportGLView.TouchTool.AddSupport
            Toast.makeText(this, "Touch tool: ${glView.activeTool}", Toast.LENGTH_SHORT).show()
        }
        addBtn("Resin Exp", "#5C4B7A") {
            val types = arrayOf(
                "Standard (1.10 g/mL)",
                "Plant-Based / Eco (1.08 g/mL)",
                "ABS-Like (1.12 g/mL)",
                "Water-Washable (1.11 g/mL)",
                "Fast / 8K Rapid (1.09 g/mL)",
                "Tough / Engineering (1.15 g/mL)",
                "Flexible / TPU (1.14 g/mL)",
                "Ceramic-Filled (1.45 g/mL)",
                "Castable Jewelry (1.13 g/mL)"
            )
            AlertDialog.Builder(this)
                .setTitle("Estimate & Apply Resin Exposure (NEON)")
                .setItems(types) { _, which ->
                    runNativeMsg { NativeEngine.nativeEstimateResinExposure(which, 0f, 2, 0.05f) }
                }
                .show()
        }
        addBtn("Sup Thick", "#6E4B2B") {
            val types = arrayOf(
                "Standard Photopolymer",
                "Plant-Based / Eco",
                "ABS-Like",
                "Water-Washable",
                "Fast / 8K Rapid",
                "Tough / Engineering",
                "Flexible / TPU",
                "Ceramic-Filled",
                "Castable Jewelry"
            )
            val temps = arrayOf("14 C (Very Cold)", "18 C (Cool)", "21 C (Mild)", "25 C (Warm/Optimal)")
            val tempVals = floatArrayOf(14f, 18f, 21f, 25f)
            AlertDialog.Builder(this)
                .setTitle("Anti-Snap Supports: Select Resin")
                .setItems(types) { _, rIdx ->
                    AlertDialog.Builder(this)
                        .setTitle("Select Room Temperature")
                        .setItems(temps) { _, tIdx ->
                            runNativeMsg {
                                NativeEngine.nativeEstimateSupportThickness(rIdx, tempVals[tIdx], 0, true)
                            }
                        }
                        .show()
                }
                .show()
        }
        addBtn("Strength", "#3B5998") {
            val resins = arrayOf(
                "Standard", "Plant-Based", "ABS-Like", "Water-Washable",
                "Fast 8K", "Tough Engineering", "Flexible TPU", "Ceramic-Filled", "Castable"
            )
            val shapes = arrayOf(
                "Auto (Selected Model)", "Plate / Beam", "Cantilever Bracket",
                "Hollow Box", "Solid Cylinder / Rod", "Hollow Tube / Pipe",
                "Cone / Frustum", "Hollow Sphere / Dome", "Torus / Ring"
            )
            AlertDialog.Builder(this)
                .setTitle("Strength (N / kg): Select Resin")
                .setItems(resins) { _, rIdx ->
                    AlertDialog.Builder(this)
                        .setTitle("Select Geometric Figure")
                        .setItems(shapes) { _, sIdx ->
                            runNativeMsg {
                                NativeEngine.nativeEvaluateStructuralStrength(
                                    rIdx, sIdx - 1, 0, 2.5f, 2.0f
                                )
                            }
                        }
                        .show()
                }
                .show()
        }
        addBtn("Slice Halot R6", "#7A4B2B") {
            bgExecutor.execute {
                val out = File(getExternalFilesDir(null), "halot_r6_export.cxdlpv4")
                val msg = NativeEngine.nativeSliceHalotR6(out.absolutePath, 0.05f, 1.8f, 25.0f, 4)
                runOnUiThread {
                    refreshStatus()
                    Toast.makeText(this, msg, Toast.LENGTH_LONG).show()
                }
            }
        }
        addBtn("Save STL", "#2D6A4F") { saveStlLauncher.launch("stlclo_model.stl") }
        addBtn("Save OBJ", "#2D6A4F") { saveObjLauncher.launch("stlclo_model.obj") }
        addBtn("Frame") { runNative { NativeEngine.nativeFrameAll() } }

        barScroll.addView(bar)
        root.addView(barScroll)
        setContentView(root)
        refreshStatus()
    }

    private fun runNative(action: () -> Unit) {
        glView.queueEvent {
            action()
            runOnUiThread {
                glView.requestRender()
                refreshStatus()
            }
        }
    }

    private fun runNativeMsg(action: () -> String) {
        bgExecutor.execute {
            val msg = action()
            runOnUiThread {
                glView.requestRender()
                refreshStatus()
                Toast.makeText(this, msg, Toast.LENGTH_SHORT).show()
            }
        }
    }

    private fun refreshStatus() {
        statusBar.text = NativeEngine.nativeGetStatusSummary()
    }

    override fun onResume() { super.onResume(); glView.onResume() }
    override fun onPause() { super.onPause(); glView.onPause() }
}
