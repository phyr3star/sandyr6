package com.sandyr6.android

import android.content.Context
import android.graphics.Color
import android.graphics.Typeface
import android.view.Gravity
import android.view.View
import android.widget.Button
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import org.json.JSONObject
import java.util.Locale

data class ResinBlendSnapshot(
    val crealityPreset: Int,
    val resinType: Int,
    val blendEnabled: Boolean,
    val b1Preset: Int, val b1Pct: Float,
    val b2Preset: Int, val b2Pct: Float,
    val b3Preset: Int, val b3Pct: Float,
    val roomTempC: Float,
    val humidityPct: Float,
    val vatFilm: Int,
    val fepAgePrints: Int
)

class SupportsTabController(
    private val ctx: Context,
    private val onRunAsync: (() -> String) -> Unit,
    private val onSetTouchTool: (ViewportGLView.TouchTool) -> Unit,
    private val onOverhangChanged: (Boolean, Float) -> Unit,
    private val onMotionSynced: (liftH: Float, liftSpd: Float, lightOff: Float) -> Unit
) {
    private val zLiftEd = UiKit.makeNumEdit(ctx, "5.0")
    private val overDegEd = UiKit.makeNumEdit(ctx, "45")
    private val densityEd = UiKit.makeNumEdit(ctx, "50", decimal = false)
    private val tipEd = UiKit.makeNumEdit(ctx, "0.50")
    private val midEd = UiKit.makeNumEdit(ctx, "1.20")
    private val botEd = UiKit.makeNumEdit(ctx, "4.20")
    private val raftCb = UiKit.makeCheck(ctx, "Skate Raft", false)
    private val braceCb = UiKit.makeCheck(ctx, "X-Bracing", true)
    private val overhangCb = UiKit.makeCheck(ctx, "Red Overhangs", false)

    private val crealitySp = UiKit.makeSpinner(ctx, UiKit.CREALITY_PRESETS_WITH_GENERIC, 1)
    private val resinSp = UiKit.makeSpinner(ctx, UiKit.RESIN_NAMES, 0)
    private val blendCb = UiKit.makeCheck(ctx, "Custom Resin Mix (% Blend)", false)
    private val b1Sp = UiKit.makeSpinner(ctx, UiKit.CREALITY_RESINS, 2) // Creality Plant-Based PLA
    private val b1PctEd = UiKit.makeNumEdit(ctx, "30", decimal = false)
    private val b2Sp = UiKit.makeSpinner(ctx, UiKit.CREALITY_RESINS, 0) // Creality Standard UV
    private val b2PctEd = UiKit.makeNumEdit(ctx, "70", decimal = false)
    private val b3Sp = UiKit.makeSpinner(ctx, UiKit.CREALITY_RESINS, 6) // Optional 3rd (ABS-Like 2.0)
    private val b3PctEd = UiKit.makeNumEdit(ctx, "0", decimal = false)
    private val tempEd = UiKit.makeNumEdit(ctx, "22")
    private val humEd = UiKit.makeNumEdit(ctx, "45", decimal = false)
    private val vatSp = UiKit.makeSpinner(ctx, UiKit.VAT_FILMS, 0)
    private val fepAgeEd = UiKit.makeNumEdit(ctx, "10", decimal = false)
    private val pigmentSp = UiKit.makeSpinner(ctx, UiKit.PIGMENT_NAMES, 2)
    private val cavitySp = UiKit.makeSpinner(ctx, UiKit.CAVITY_TYPES, 0)
    private val tiltEd = UiKit.makeNumEdit(ctx, "25", decimal = false)
    private val expMarginEd = UiKit.makeNumEdit(ctx, "0", decimal = false)
    private val antiSnapResult = UiKit.makeResultBox(ctx, "Anti-Snap Engine v2: choose Creality resin or custom % blend, then tap Calculate.")

    fun buildSupportsPlacementView(): View {
        val scroll = ScrollView(ctx)
        val col = LinearLayout(ctx).apply { orientation = LinearLayout.VERTICAL }

        val supCard = UiKit.makeCard(ctx, "Supports Engine v3 (Non-Zero Union, Y-Branches & Slice Verify)")
        supCard.addView(UiKit.makeRow(ctx, 0,
            UiKit.makeBtn(ctx, "+Fine/Keycap", "#2B5D8C") { onRunAsync { NativeEngine.nativeAutoSupports(3) } },
            UiKit.makeBtn(ctx, "+Light", "#2C5B7C") { onRunAsync { NativeEngine.nativeAutoSupports(0) } },
            UiKit.makeBtn(ctx, "+Medium", "#2B7A4B") { onRunAsync { NativeEngine.nativeAutoSupports(1) } },
            UiKit.makeBtn(ctx, "+Heavy", "#6E4B2B") { onRunAsync { NativeEngine.nativeAutoSupports(2) } }
        ))
        supCard.addView(UiKit.makeRow(ctx, 5,
            UiKit.makeBtn(ctx, "Clear Sup", "#8A2C2C") { onRunAsync { NativeEngine.nativeClearSupportsSelected() } },
            UiKit.makeBtn(ctx, "Manual +Pin", "#2C6AA0") { onSetTouchTool(ViewportGLView.TouchTool.AddSupport) },
            UiKit.makeBtn(ctx, "Manual -Pin", "#7A3B2B") { onSetTouchTool(ViewportGLView.TouchTool.DeleteSupport) }
        ))
        supCard.addView(UiKit.makeRow(ctx, 5,
            UiKit.makeBtn(ctx, "Sup -> Obj", "#3B6E5C") { onRunAsync { NativeEngine.nativeCopySupportsStandalone() } },
            UiKit.makeBtn(ctx, "Merge+Fix", "#2F5D8C") { onRunAsync { NativeEngine.nativeMergeAndRepairSelected() } }
        ))
        supCard.addView(UiKit.makeRow(ctx, 6,
            UiKit.makeLabeled(ctx, "Z-Lift (mm)", zLiftEd),
            UiKit.makeLabeled(ctx, "Overhang (°)", overDegEd),
            UiKit.makeLabeled(ctx, "Density (%)", densityEd)
        ))
        supCard.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "Tip Ø (mm)", tipEd),
            UiKit.makeLabeled(ctx, "Shaft Ø (mm)", midEd),
            UiKit.makeLabeled(ctx, "Foot Ø (mm)", botEd)
        ))
        overhangCb.setOnCheckedChangeListener { _, on ->
            onOverhangChanged(on, overDegEd.text.toString().toFloatOrNull() ?: 45f)
        }
        supCard.addView(UiKit.makeRow(ctx, 4, raftCb, braceCb, overhangCb))
        supCard.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeBtn(ctx, "Generate Custom Auto Supports", "#2B7A4B") {
                onRunAsync {
                    NativeEngine.nativeAutoSupportsCustom(
                        -1,
                        zLiftEd.text.toString().toFloatOrNull() ?: 5.0f,
                        overDegEd.text.toString().toFloatOrNull() ?: 45f,
                        densityEd.text.toString().toFloatOrNull() ?: 50f,
                        tipEd.text.toString().toFloatOrNull() ?: 0.50f,
                        midEd.text.toString().toFloatOrNull() ?: 1.20f,
                        botEd.text.toString().toFloatOrNull() ?: 4.20f,
                        raftCb.isChecked,
                        braceCb.isChecked
                    )
                }
            }
        ))
        col.addView(supCard)
        scroll.addView(col)
        return scroll
    }

    fun buildAntiSnapView(): View {
        val scroll = ScrollView(ctx)
        val col = LinearLayout(ctx).apply { orientation = LinearLayout.VERTICAL }

        val antiCard = UiKit.makeCard(ctx, "Anti-Snap Engine v2 (Creality Presets, Blends & 13 Factors)")
        antiCard.addView(UiKit.makeLabeled(ctx, "Creality Resin Preset", crealitySp))
        antiCard.addView(UiKit.makeLabeled(ctx, "Generic Chemistry (when Generic selected)", resinSp))
        antiCard.addView(blendCb)

        val blendBox = LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            visibility = View.GONE
            setPadding(UiKit.dp(ctx, 4), UiKit.dp(ctx, 4), UiKit.dp(ctx, 4), UiKit.dp(ctx, 4))
            background = UiKit.roundBg(ctx, "#131820", "#2A3444")
        }
        blendBox.addView(UiKit.makeRow(ctx, 2,
            UiKit.makeLabeled(ctx, "Resin A", b1Sp),
            UiKit.makeLabeled(ctx, "A %", b1PctEd)
        ))
        blendBox.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "Resin B", b2Sp),
            UiKit.makeLabeled(ctx, "B %", b2PctEd)
        ))
        blendBox.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "Resin C (opt)", b3Sp),
            UiKit.makeLabeled(ctx, "C %", b3PctEd)
        ))
        blendBox.addView(UiKit.makeRow(ctx, 5,
            UiKit.makeBtn(ctx, "30 PLA/70 Std", "#293240") { setQuickMix(2, 30, 0, 70, 6, 0) },
            UiKit.makeBtn(ctx, "50 PLA/50 Std+", "#293240") { setQuickMix(2, 50, 1, 50, 6, 0) },
            UiKit.makeBtn(ctx, "20 ABS2/80 Std", "#293240") { setQuickMix(6, 20, 0, 80, 2, 0) },
            UiKit.makeBtn(ctx, "15 Flx/85 ABS2", "#293240") { setQuickMix(10, 15, 6, 85, 0, 0) }
        ))
        blendCb.setOnCheckedChangeListener { _, on ->
            blendBox.visibility = if (on) View.VISIBLE else View.GONE
        }
        antiCard.addView(blendBox)

        antiCard.addView(UiKit.makeRow(ctx, 5,
            UiKit.makeLabeled(ctx, "Temp (°C)", tempEd),
            UiKit.makeLabeled(ctx, "Humidity (%)", humEd),
            UiKit.makeLabeled(ctx, "FEP Prints", fepAgeEd)
        ))
        antiCard.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "Vat Release Film", vatSp),
            UiKit.makeLabeled(ctx, "Pigment", pigmentSp)
        ))
        antiCard.addView(UiKit.makeLabeled(ctx, "Cavity / Suction Cup", cavitySp))
        antiCard.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "Model Tilt (°)", tiltEd),
            UiKit.makeLabeled(ctx, "Exp Margin (%)", expMarginEd)
        ))
        antiCard.addView(UiKit.makeRow(ctx, 6,
            UiKit.makeBtn(ctx, "Calculate Anti-Snap", "#5C4B7A") { runAntiSnap(false) },
            UiKit.makeBtn(ctx, "Apply Thickness & Lift", "#6E4B2B") { runAntiSnap(true) }
        ))
        antiCard.addView(antiSnapResult, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { topMargin = UiKit.dp(ctx, 6) })
        col.addView(antiCard)

        scroll.addView(col)
        return scroll
    }

    fun blendSnapshot(): ResinBlendSnapshot = ResinBlendSnapshot(
        crealityPreset = crealitySp.selectedItemPosition,
        resinType = resinSp.selectedItemPosition,
        blendEnabled = blendCb.isChecked,
        b1Preset = b1Sp.selectedItemPosition + 1,
        b1Pct = b1PctEd.text.toString().toFloatOrNull() ?: 0f,
        b2Preset = b2Sp.selectedItemPosition + 1,
        b2Pct = b2PctEd.text.toString().toFloatOrNull() ?: 0f,
        b3Preset = b3Sp.selectedItemPosition + 1,
        b3Pct = b3PctEd.text.toString().toFloatOrNull() ?: 0f,
        roomTempC = tempEd.text.toString().toFloatOrNull() ?: 22f,
        humidityPct = humEd.text.toString().toFloatOrNull() ?: 45f,
        vatFilm = vatSp.selectedItemPosition,
        fepAgePrints = fepAgeEd.text.toString().toIntOrNull() ?: 10
    )

    private fun setQuickMix(p1: Int, pct1: Int, p2: Int, pct2: Int, p3: Int, pct3: Int) {
        b1Sp.setSelection(p1); b1PctEd.setText(pct1.toString())
        b2Sp.setSelection(p2); b2PctEd.setText(pct2.toString())
        b3Sp.setSelection(p3); b3PctEd.setText(pct3.toString())
        runAntiSnap(false)
    }

    private fun runAntiSnap(applyNow: Boolean) {
        val cIdx = crealitySp.selectedItemPosition
        val rIdx = resinSp.selectedItemPosition
        val useBlend = blendCb.isChecked
        val p1 = b1Sp.selectedItemPosition + 1
        val pct1 = b1PctEd.text.toString().toFloatOrNull() ?: 0f
        val p2 = b2Sp.selectedItemPosition + 1
        val pct2 = b2PctEd.text.toString().toFloatOrNull() ?: 0f
        val p3 = b3Sp.selectedItemPosition + 1
        val pct3 = b3PctEd.text.toString().toFloatOrNull() ?: 0f
        val temp = tempEd.text.toString().toFloatOrNull() ?: 22f
        val hum = humEd.text.toString().toFloatOrNull() ?: 45f
        val vatIdx = vatSp.selectedItemPosition
        val fepAge = fepAgeEd.text.toString().toIntOrNull() ?: 10
        val pigIdx = pigmentSp.selectedItemPosition
        val cavIdx = cavitySp.selectedItemPosition
        val tilt = tiltEd.text.toString().toFloatOrNull() ?: 25f
        val expM = expMarginEd.text.toString().toFloatOrNull() ?: 0f

        onRunAsync {
            val json = JSONObject(NativeEngine.nativeEstimateSupportThicknessV2Json(
                cIdx, rIdx, useBlend, p1, pct1, p2, pct2, p3, pct3,
                temp, hum, vatIdx, fepAge, pigIdx, cavIdx, tilt, expM, applyNow
            ))
            val tip = json.optDouble("tipDia", 0.5).toFloat()
            val mid = json.optDouble("midDia", 1.2).toFloat()
            val bot = json.optDouble("botDia", 4.2).toFloat()
            val den = json.optDouble("densityPct", 50.0).toInt()
            val raft = json.optBoolean("addRaft", false)
            val liftH = json.optDouble("liftH", 5.5).toFloat()
            val liftSpd = json.optDouble("liftSpd", 100.0).toFloat()
            val loff = json.optDouble("lightOff", 1.5).toFloat()

            val summary = String.format(
                Locale.US,
                "Resin: %s\n" +
                "Risk: %s (%.2fx peel, %.1f N) | Top Driver: %s\n" +
                "State: ~%.0f mPa·s | Green %.1f MPa | %.2f g/mL | %.1fx SF\n" +
                "Tip: %.2f mm (depth %.2f mm) | Shaft: %.2f mm | Foot: %.2f mm\n" +
                "Density: %d%% | Min Pins: %d | Raft: %s\n" +
                "Safe Lift: %.1f mm @ %.0f mm/m | Light-Off: %.1f s\n%s",
                json.optString("blendSummary"),
                json.optString("risk"), json.optDouble("peelMult"), json.optDouble("peelForceN"),
                json.optString("dominantRisk"),
                json.optDouble("viscMpaS"), json.optDouble("greenMpa"), json.optDouble("density"), json.optDouble("safetyFactor"),
                tip, json.optDouble("contactDepth"), mid, bot,
                den, json.optInt("minPins"), if (raft) "YES" else "Optional",
                liftH, liftSpd, loff, json.optString("advice")
            )
            antiSnapResult.post {
                antiSnapResult.text = summary
                if (applyNow) {
                    tipEd.setText(String.format(Locale.US, "%.2f", tip))
                    midEd.setText(String.format(Locale.US, "%.2f", mid))
                    botEd.setText(String.format(Locale.US, "%.2f", bot))
                    densityEd.setText(den.toString())
                    raftCb.isChecked = raft
                    onMotionSynced(liftH, liftSpd, loff)
                }
            }
            if (applyNow) "Applied Anti-Snap v2 (${json.optString("risk")} risk) & safe lift."
            else "Calculated Anti-Snap v2 (${json.optString("risk")} risk)."
        }
    }

    fun writeProjectJson(root: JSONObject) {
        root.put("supports", JSONObject().apply {
            put("zLiftMm", zLiftEd.text.toString().toDoubleOrNull() ?: 5.0)
            put("overhangAngleDeg", overDegEd.text.toString().toDoubleOrNull() ?: 45.0)
            put("densityPercent", densityEd.text.toString().toDoubleOrNull() ?: 50.0)
            put("topDiameterMm", tipEd.text.toString().toDoubleOrNull() ?: 0.50)
            put("midDiameterMm", midEd.text.toString().toDoubleOrNull() ?: 1.20)
            put("bottomDiameterMm", botEd.text.toString().toDoubleOrNull() ?: 4.20)
            put("addRaft", raftCb.isChecked)
            put("crossBracing", braceCb.isChecked)
        })
        root.put("resinShared", JSONObject().apply {
            put("crealityPreset", crealitySp.selectedItemPosition)
            put("useBlend", blendCb.isChecked)
            put("blend1Preset", b1Sp.selectedItemPosition)
            put("blend1Pct", b1PctEd.text.toString().toIntOrNull() ?: 30)
            put("blend2Preset", b2Sp.selectedItemPosition)
            put("blend2Pct", b2PctEd.text.toString().toIntOrNull() ?: 70)
            put("blend3Preset", b3Sp.selectedItemPosition)
            put("blend3Pct", b3PctEd.text.toString().toIntOrNull() ?: 0)
            put("resinType", resinSp.selectedItemPosition)
            put("pigment", pigmentSp.selectedItemPosition)
            put("roomTempC", tempEd.text.toString().toDoubleOrNull() ?: 22.0)
            put("humidityPct", humEd.text.toString().toIntOrNull() ?: 45)
            put("vatFilm", vatSp.selectedItemPosition)
            put("fepAgePrints", fepAgeEd.text.toString().toIntOrNull() ?: 10)
            put("cavityType", cavitySp.selectedItemPosition)
            put("tiltDeg", tiltEd.text.toString().toIntOrNull() ?: 25)
            put("expMarginPct", expMarginEd.text.toString().toIntOrNull() ?: 0)
        })
    }

    fun applyProjectJson(root: JSONObject) {
        root.optJSONObject("supports")?.let { s ->
            if (s.has("zLiftMm")) zLiftEd.setText(String.format(Locale.US, "%.1f", s.optDouble("zLiftMm", 5.0)))
            if (s.has("overhangAngleDeg")) overDegEd.setText(String.format(Locale.US, "%.0f", s.optDouble("overhangAngleDeg", 45.0)))
            if (s.has("densityPercent")) densityEd.setText(s.optInt("densityPercent", 50).toString())
            if (s.has("topDiameterMm")) tipEd.setText(String.format(Locale.US, "%.2f", s.optDouble("topDiameterMm", 0.50)))
            if (s.has("midDiameterMm")) midEd.setText(String.format(Locale.US, "%.2f", s.optDouble("midDiameterMm", 1.20)))
            if (s.has("bottomDiameterMm")) botEd.setText(String.format(Locale.US, "%.2f", s.optDouble("bottomDiameterMm", 4.20)))
            if (s.has("addRaft")) raftCb.isChecked = s.optBoolean("addRaft", false)
            if (s.has("crossBracing")) braceCb.isChecked = s.optBoolean("crossBracing", true)
        }
        root.optJSONObject("resinShared")?.let { r ->
            r.optInt("crealityPreset", -1).takeIf { it in 0 until crealitySp.count }?.let { crealitySp.setSelection(it) }
            if (r.has("useBlend")) blendCb.isChecked = r.optBoolean("useBlend", false)
            r.optInt("blend1Preset", -1).takeIf { it in 0 until b1Sp.count }?.let { b1Sp.setSelection(it) }
            if (r.has("blend1Pct")) b1PctEd.setText(r.optInt("blend1Pct", 30).toString())
            r.optInt("blend2Preset", -1).takeIf { it in 0 until b2Sp.count }?.let { b2Sp.setSelection(it) }
            if (r.has("blend2Pct")) b2PctEd.setText(r.optInt("blend2Pct", 70).toString())
            r.optInt("blend3Preset", -1).takeIf { it in 0 until b3Sp.count }?.let { b3Sp.setSelection(it) }
            if (r.has("blend3Pct")) b3PctEd.setText(r.optInt("blend3Pct", 0).toString())
            r.optInt("resinType", -1).takeIf { it in 0 until resinSp.count }?.let { resinSp.setSelection(it) }
            r.optInt("pigment", -1).takeIf { it in 0 until pigmentSp.count }?.let { pigmentSp.setSelection(it) }
            if (r.has("roomTempC")) tempEd.setText(String.format(Locale.US, "%.1f", r.optDouble("roomTempC", 22.0)))
            if (r.has("humidityPct")) humEd.setText(r.optInt("humidityPct", 45).toString())
            r.optInt("vatFilm", -1).takeIf { it in 0 until vatSp.count }?.let { vatSp.setSelection(it) }
            if (r.has("fepAgePrints")) fepAgeEd.setText(r.optInt("fepAgePrints", 10).toString())
            r.optInt("cavityType", -1).takeIf { it in 0 until cavitySp.count }?.let { cavitySp.setSelection(it) }
            if (r.has("tiltDeg")) tiltEd.setText(r.optInt("tiltDeg", 25).toString())
            if (r.has("expMarginPct")) expMarginEd.setText(r.optInt("expMarginPct", 0).toString())
        }
    }
}

class EstimateTabController(
    private val ctx: Context,
    private val onRunAsync: (() -> String) -> Unit,
    private val getActiveBlend: () -> ResinBlendSnapshot,
    private val onApplyExposureToSlicer: (layerH: Float, expS: Float, botExpS: Float, botLayers: Int, loffS: Float, liftH: Float, liftSpd: Float) -> Unit
) {
    val layerHEd = UiKit.makeNumEdit(ctx, "0.05")
    val expEd = UiKit.makeNumEdit(ctx, "2.0")
    val botExpEd = UiKit.makeNumEdit(ctx, "25.0")
    val botLayersEd = UiKit.makeNumEdit(ctx, "4", decimal = false)
    val loffEd = UiKit.makeNumEdit(ctx, "1.5")
    val liftHEd = UiKit.makeNumEdit(ctx, "5.5")
    val liftSpdEd = UiKit.makeNumEdit(ctx, "110")
    val densityEd = UiKit.makeNumEdit(ctx, "1.12")
    val costEd = UiKit.makeNumEdit(ctx, "30.0")
    private val printResult = UiKit.makeResultBox(ctx, "Tap Refresh Print Estimate to calculate Halot R6 time, resin & cost.")

    private val crealitySp = UiKit.makeSpinner(ctx, UiKit.CREALITY_PRESETS_WITH_GENERIC, 1)
    private val useMixCb = UiKit.makeCheck(ctx, "Use Active Blend from Supports Tab", false)
    private val resinSp = UiKit.makeSpinner(ctx, UiKit.RESIN_NAMES, 0)
    private val pigmentSp = UiKit.makeSpinner(ctx, UiKit.PIGMENT_NAMES, 2)
    private val tempEd = UiKit.makeNumEdit(ctx, "22")
    private val uvEd = UiKit.makeNumEdit(ctx, "5.0")
    private val lcdHrsEd = UiKit.makeNumEdit(ctx, "0", decimal = false)
    private val expResult = UiKit.makeResultBox(ctx, "NEON Jacobs' Exposure v2: choose Creality resin or active blend + vat/LCD state.")

    fun buildPrintEstimateView(): View {
        val scroll = ScrollView(ctx)
        val col = LinearLayout(ctx).apply { orientation = LinearLayout.VERTICAL }

        val estCard = UiKit.makeCard(ctx, "Halot R6 Print Time, Resin & Cost Estimator")
        estCard.addView(UiKit.makeRow(ctx, 0,
            UiKit.makeLabeled(ctx, "Layer (mm)", layerHEd),
            UiKit.makeLabeled(ctx, "Normal Exp (s)", expEd),
            UiKit.makeLabeled(ctx, "Bot Exp (s)", botExpEd)
        ))
        estCard.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "Bot Layers", botLayersEd),
            UiKit.makeLabeled(ctx, "Light-Off (s)", loffEd),
            UiKit.makeLabeled(ctx, "Lift (mm)", liftHEd)
        ))
        estCard.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "Lift Spd (mm/m)", liftSpdEd),
            UiKit.makeLabeled(ctx, "Density (g/mL)", densityEd),
            UiKit.makeLabeled(ctx, "Cost / L ($)", costEd)
        ))
        estCard.addView(UiKit.makeRow(ctx, 5,
            UiKit.makeBtn(ctx, "Refresh Print Estimate", "#2F5D8C") { refreshEstimate() }
        ))
        estCard.addView(printResult, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { topMargin = UiKit.dp(ctx, 6) })
        col.addView(estCard)
        scroll.addView(col)
        return scroll
    }

    fun buildExposureView(): View {
        val scroll = ScrollView(ctx)
        val col = LinearLayout(ctx).apply { orientation = LinearLayout.VERTICAL }

        val jacobsCard = UiKit.makeCard(ctx, "NEON Resin Exposure v2 (Creality Presets, Blends & Viscosity)")
        jacobsCard.addView(UiKit.makeLabeled(ctx, "Creality Resin Preset", crealitySp))
        jacobsCard.addView(useMixCb)
        jacobsCard.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "Generic Chemistry", resinSp),
            UiKit.makeLabeled(ctx, "Pigment / Color", pigmentSp)
        ))
        jacobsCard.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "Vat Temp (°C)", tempEd),
            UiKit.makeLabeled(ctx, "UV (mW/cm²)", uvEd),
            UiKit.makeLabeled(ctx, "LCD Age (hrs)", lcdHrsEd)
        ))
        jacobsCard.addView(UiKit.makeRow(ctx, 6,
            UiKit.makeBtn(ctx, "Estimate Exposure", "#5C4B7A") { runExposure(false) },
            UiKit.makeBtn(ctx, "Apply to Halot R6 Slicer", "#2B7A4B") { runExposure(true) }
        ))
        jacobsCard.addView(expResult, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { topMargin = UiKit.dp(ctx, 6) })
        col.addView(jacobsCard)

        scroll.addView(col)
        return scroll
    }

    fun syncMotion(liftH: Float, liftSpd: Float, lightOff: Float) {
        liftHEd.setText(String.format(Locale.US, "%.1f", liftH))
        liftSpdEd.setText(String.format(Locale.US, "%.0f", liftSpd))
        loffEd.setText(String.format(Locale.US, "%.1f", lightOff))
    }

    fun applyUvFromSimulator(uvMw: Float) {
        uvEd.setText(String.format(Locale.US, "%.1f", uvMw.coerceIn(1.0f, 20.0f)))
        runExposure(false)
    }

    fun writeProjectJson(root: JSONObject) {
        root.put("exposure", JSONObject().apply {
            put("densityGml", densityEd.text.toString().toDoubleOrNull() ?: 1.12)
            put("pricePerLiter", costEd.text.toString().toDoubleOrNull() ?: 30.0)
            put("crealityPreset", crealitySp.selectedItemPosition)
            put("useBlend", useMixCb.isChecked)
            put("resinType", resinSp.selectedItemPosition)
            put("pigment", pigmentSp.selectedItemPosition)
            put("tempC", tempEd.text.toString().toDoubleOrNull() ?: 22.0)
            put("uvMwCm2", uvEd.text.toString().toDoubleOrNull() ?: 5.0)
            put("lcdAgeHours", lcdHrsEd.text.toString().toIntOrNull() ?: 0)
        })
    }

    fun applyProjectJson(root: JSONObject) {
        root.optJSONObject("slice")?.let { s ->
            if (s.has("layerHeightMm")) layerHEd.setText(String.format(Locale.US, "%.2f", s.optDouble("layerHeightMm", 0.05)))
            if (s.has("normalExposureS")) expEd.setText(String.format(Locale.US, "%.2f", s.optDouble("normalExposureS", 2.0)))
            if (s.has("bottomExposureS")) botExpEd.setText(String.format(Locale.US, "%.1f", s.optDouble("bottomExposureS", 25.0)))
            if (s.has("bottomLayers")) botLayersEd.setText(s.optInt("bottomLayers", 4).toString())
            if (s.has("lightOffDelayS")) loffEd.setText(String.format(Locale.US, "%.1f", s.optDouble("lightOffDelayS", 1.5)))
            if (s.has("liftHeightMm")) liftHEd.setText(String.format(Locale.US, "%.1f", s.optDouble("liftHeightMm", 5.5)))
            if (s.has("liftSpeedMmM")) liftSpdEd.setText(String.format(Locale.US, "%.0f", s.optDouble("liftSpeedMmM", 110.0)))
        }
        root.optJSONObject("exposure")?.let { e ->
            if (e.has("densityGml")) densityEd.setText(String.format(Locale.US, "%.2f", e.optDouble("densityGml", 1.12)))
            if (e.has("pricePerLiter")) costEd.setText(String.format(Locale.US, "%.1f", e.optDouble("pricePerLiter", 30.0)))
            e.optInt("crealityPreset", -1).takeIf { it in 0 until crealitySp.count }?.let { crealitySp.setSelection(it) }
            if (e.has("useBlend")) useMixCb.isChecked = e.optBoolean("useBlend", false)
            e.optInt("resinType", -1).takeIf { it in 0 until resinSp.count }?.let { resinSp.setSelection(it) }
            e.optInt("pigment", -1).takeIf { it in 0 until pigmentSp.count }?.let { pigmentSp.setSelection(it) }
            if (e.has("tempC")) tempEd.setText(String.format(Locale.US, "%.1f", e.optDouble("tempC", 22.0)))
            if (e.has("uvMwCm2")) uvEd.setText(String.format(Locale.US, "%.1f", e.optDouble("uvMwCm2", 5.0)))
            if (e.has("lcdAgeHours")) lcdHrsEd.setText(e.optInt("lcdAgeHours", 0).toString())
        }
    }

    fun refreshEstimate() {
        val lh = layerHEd.text.toString().toFloatOrNull() ?: 0.05f
        val exp = expEd.text.toString().toFloatOrNull() ?: 2.0f
        val bExp = botExpEd.text.toString().toFloatOrNull() ?: 25.0f
        val bL = botLayersEd.text.toString().toIntOrNull() ?: 4
        val loff = loffEd.text.toString().toFloatOrNull() ?: 1.5f
        val liftH = liftHEd.text.toString().toFloatOrNull() ?: 5.5f
        val liftS = liftSpdEd.text.toString().toFloatOrNull() ?: 110f
        val dens = densityEd.text.toString().toFloatOrNull() ?: 1.10f
        val cost = costEd.text.toString().toFloatOrNull() ?: 30f

        onRunAsync {
            val j = JSONObject(NativeEngine.nativeGetPrintEstimateJson(lh, exp, bExp, bL, loff, liftH, liftS, dens, cost))
            val totalS = j.optDouble("totalTimeS", 0.0).toInt()
            val h = totalS / 3600
            val m = (totalS % 3600) / 60
            val s = totalS % 60
            val timeStr = if (h > 0) "${h}h ${m}m ${s}s" else "${m}m ${s}s"
            val fits = if (j.optBoolean("fitsHalotR6")) "FITS HALOT R6" else "EXCEEDS PLATE!"
            val txt = String.format(
                Locale.US,
                "Total Time: %s  (%d layers: %d bot + %d norm)\n" +
                "Breakdown: Bot %.0fs | Norm %.0fs | Off %.0fs | Z-Move %.0fs\n" +
                "Resin: %.2f mL (Model %.2f + Sup %.2f + Wash %.2f mL)\n" +
                "Weight: %.1f g | Est. Cost: $%.2f (%.1f%% of 1L bottle)\n" +
                "Bounds: %.1f x %.1f x %.1f mm — %s",
                timeStr, j.optInt("totalLayers"), j.optInt("bottomLayers"), j.optInt("normalLayers"),
                j.optDouble("bottomExpS"), j.optDouble("normalExpS"), j.optDouble("lightOffS"), j.optDouble("zMotionS"),
                j.optDouble("totalMl"), j.optDouble("modelMl"), j.optDouble("supportMl"), j.optDouble("washLossMl"),
                j.optDouble("weightG"), j.optDouble("cost"), j.optDouble("bottlePct"),
                j.optDouble("sizeX"), j.optDouble("sizeY"), j.optDouble("sizeZ"), fits
            )
            printResult.post { printResult.text = txt }
            "Updated print estimate ($timeStr, ${String.format(Locale.US, "%.1f", j.optDouble("totalMl"))} mL)."
        }
    }

    private fun runExposure(applyNow: Boolean) {
        val snap = getActiveBlend()
        val cIdx = crealitySp.selectedItemPosition
        val rIdx = resinSp.selectedItemPosition
        val useBlend = useMixCb.isChecked || snap.blendEnabled
        val pIdx = pigmentSp.selectedItemPosition
        val dens = densityEd.text.toString().toFloatOrNull() ?: 0f
        val lh = layerHEd.text.toString().toFloatOrNull() ?: 0.05f
        val temp = tempEd.text.toString().toFloatOrNull() ?: snap.roomTempC
        val uv = uvEd.text.toString().toFloatOrNull() ?: 5.0f
        val lcdHrs = lcdHrsEd.text.toString().toIntOrNull() ?: 0

        onRunAsync {
            val j = JSONObject(NativeEngine.nativeEstimateResinExposureV2Json(
                cIdx, rIdx, useBlend,
                snap.b1Preset, snap.b1Pct, snap.b2Preset, snap.b2Pct, snap.b3Preset, snap.b3Pct,
                dens, pIdx, lh, temp, snap.humidityPct, uv, snap.vatFilm, snap.fepAgePrints, lcdHrs, applyNow
            ))
            val nExp = j.optDouble("normalExpS", 2.0).toFloat()
            val bExp = j.optDouble("bottomExpS", 25.0).toFloat()
            val bL = j.optInt("bottomLayers", 4)
            val loff = j.optDouble("lightOffS", 1.5).toFloat()
            val lH = j.optDouble("liftHeightMm", 5.5).toFloat()
            val lS = j.optDouble("liftSpeedMmM", 110.0).toFloat()
            val txt = String.format(
                Locale.US,
                "%s\n" +
                "Fluid: ~%.0f mPa·s | %.2f g/mL | Eff UV %.2f mW/cm²\n" +
                "Jacobs: Ec=%.1f, Dp=%.3f | Normal: %.2f s | Bot: %.1f s (%d)\n" +
                "Light-Off: %.1f s | Lift: %.1f mm @ %.0f mm/m\n%s",
                j.optString("resinName"),
                j.optDouble("viscMpaS"), j.optDouble("density"), j.optDouble("effUvMw"),
                j.optDouble("ec"), j.optDouble("dp"),
                nExp, bExp, bL, loff, lH, lS, j.optString("advice")
            )
            expResult.post {
                expResult.text = txt
                if (applyNow) {
                    expEd.setText(String.format(Locale.US, "%.2f", nExp))
                    botExpEd.setText(String.format(Locale.US, "%.1f", bExp))
                    botLayersEd.setText(bL.toString())
                    loffEd.setText(String.format(Locale.US, "%.1f", loff))
                    liftHEd.setText(String.format(Locale.US, "%.1f", lH))
                    liftSpdEd.setText(String.format(Locale.US, "%.0f", lS))
                    onApplyExposureToSlicer(lh, nExp, bExp, bL, loff, lH, lS)
                }
            }
            if (applyNow) "Applied ${j.optString("resinName")} exposure (${String.format(Locale.US, "%.2f", nExp)}s) to slicer."
            else "Estimated exposure for ${j.optString("resinName")}."
        }
    }
}

class StrengthTabController(
    private val ctx: Context,
    private val onRunAsync: (() -> String) -> Unit,
    private val getActiveBlend: () -> ResinBlendSnapshot
) {
    private val crealitySp = UiKit.makeSpinner(ctx, UiKit.CREALITY_PRESETS_WITH_GENERIC, 1)
    private val useMixCb = UiKit.makeCheck(ctx, "Use Active Blend from Supports Tab", false)
    private val resinSp = UiKit.makeSpinner(ctx, UiKit.RESIN_NAMES, 2)
    private val postCureSp = UiKit.makeSpinner(ctx, UiKit.POST_CURE_STATES, 1)
    private val loadDurSp = UiKit.makeSpinner(ctx, UiKit.LOAD_DURATIONS, 0)
    private val svcTempEd = UiKit.makeNumEdit(ctx, "22", decimal = false)
    private val shapeSp = UiKit.makeSpinner(ctx, UiKit.SHAPE_NAMES, 0)
    private val loadSp = UiKit.makeSpinner(ctx, UiKit.LOAD_MODES, 0)
    private val orientSp = UiKit.makeSpinner(ctx, UiKit.ORIENTATIONS, 1)
    private val spanEd = UiKit.makeNumEdit(ctx, "50")
    private val widthEd = UiKit.makeNumEdit(ctx, "30")
    private val heightEd = UiKit.makeNumEdit(ctx, "30")
    private val wallEd = UiKit.makeNumEdit(ctx, "2.5")
    private val targetKgEd = UiKit.makeNumEdit(ctx, "2.0")
    private val statusBanner = TextView(ctx).apply {
        text = "Tap Calculate Strength (N / kg)"
        textSize = 12.5f
        setTypeface(null, Typeface.BOLD)
        gravity = Gravity.CENTER
        setPadding(UiKit.dp(ctx, 8), UiKit.dp(ctx, 6), UiKit.dp(ctx, 8), UiKit.dp(ctx, 6))
        background = UiKit.roundBg(ctx, "#2C3340")
        setTextColor(Color.WHITE)
    }
    private val resultBox = UiKit.makeResultBox(ctx, "Evaluates Safe & Breaking load in Newtons (N) and Kilograms (kg) plus 8-point thickness curve.")
    private var lastRecWallMm: Float = 2.5f

    fun buildView(): View {
        val scroll = ScrollView(ctx)
        val col = LinearLayout(ctx).apply { orientation = LinearLayout.VERTICAL }

        val card = UiKit.makeCard(ctx, "Structural Strength v2 (Creality Presets, Blends, Cure & Creep)")
        card.addView(UiKit.makeLabeled(ctx, "Creality Resin Preset", crealitySp))
        card.addView(useMixCb)
        card.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "Generic Resin", resinSp),
            UiKit.makeLabeled(ctx, "Geometric Figure", shapeSp)
        ))
        card.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "Post-Cure State", postCureSp),
            UiKit.makeLabeled(ctx, "Load Duration / Creep", loadDurSp)
        ))
        card.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "Load Mode", loadSp),
            UiKit.makeLabeled(ctx, "Layer Orientation", orientSp),
            UiKit.makeLabeled(ctx, "Service (°C)", svcTempEd)
        ))
        card.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "Span L (mm)", spanEd),
            UiKit.makeLabeled(ctx, "Width/Ø (mm)", widthEd),
            UiKit.makeLabeled(ctx, "Height H (mm)", heightEd)
        ))
        card.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "Wall / Ø (mm)", wallEd),
            UiKit.makeLabeled(ctx, "Target Load (kg)", targetKgEd)
        ))
        card.addView(UiKit.makeRow(ctx, 6,
            UiKit.makeBtn(ctx, "Read Selected Model", "#2C5B7C") { evaluate(true) },
            UiKit.makeBtn(ctx, "Calculate (N / kg)", "#2B7A4B") { evaluate(false) }
        ))
        card.addView(UiKit.makeRow(ctx, 5,
            UiKit.makeBtn(ctx, "Send Rec. Wall -> Hollow Shell", "#5C4B7A") {
                onRunAsync { NativeEngine.nativeApplyModifier(7, 2, lastRecWallMm, 0f) }
            }
        ))
        card.addView(statusBanner, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { topMargin = UiKit.dp(ctx, 6) })
        card.addView(resultBox, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { topMargin = UiKit.dp(ctx, 6) })
        col.addView(card)

        scroll.addView(col)
        return scroll
    }

    private fun evaluate(readFromSelected: Boolean) {
        val snap = getActiveBlend()
        val cIdx = crealitySp.selectedItemPosition
        val rIdx = resinSp.selectedItemPosition
        val useBlend = useMixCb.isChecked || snap.blendEnabled
        val pcIdx = postCureSp.selectedItemPosition
        val ldIdx = loadDurSp.selectedItemPosition
        val svcT = svcTempEd.text.toString().toFloatOrNull() ?: 22f
        val sIdx = if (readFromSelected) -1 else shapeSp.selectedItemPosition
        val lIdx = loadSp.selectedItemPosition
        val oIdx = orientSp.selectedItemPosition
        val span = spanEd.text.toString().toFloatOrNull() ?: 50f
        val w = widthEd.text.toString().toFloatOrNull() ?: 30f
        val h = heightEd.text.toString().toFloatOrNull() ?: 30f
        val wall = wallEd.text.toString().toFloatOrNull() ?: 2.5f
        val tKg = targetKgEd.text.toString().toFloatOrNull() ?: 2.0f

        onRunAsync {
            val j = JSONObject(
                NativeEngine.nativeEvaluateStructuralStrengthV2Json(
                    cIdx, rIdx, useBlend,
                    snap.b1Preset, snap.b1Pct, snap.b2Preset, snap.b2Pct, snap.b3Preset, snap.b3Pct,
                    pcIdx, ldIdx, svcT, snap.roomTempC, snap.humidityPct,
                    sIdx, lIdx, oIdx, span, w, h, wall, tKg, readFromSelected
                )
            )
            val status = j.optString("status", "PASS")
            lastRecWallMm = j.optDouble("recWallMm", 2.5).toFloat()
            val curveArr = j.optJSONArray("curve")
            val curveText = buildString {
                if (curveArr != null) {
                    append("\n8-Point NEON Thickness -> Safe Load Curve:\n")
                    for (i in 0 until curveArr.length()) {
                        val pt = curveArr.getJSONObject(i)
                        append(String.format(Locale.US, " %4.1fmm: %6.1fN (%5.2fkg)", pt.optDouble("t"), pt.optDouble("n"), pt.optDouble("kg")))
                        if (i % 2 == 1) append("\n")
                    }
                }
            }
            val txt = String.format(
                Locale.US,
                "Resin: %s (Derating %.0f%% | HDT %.0f°C | Print ~%.0f mPa·s)\n" +
                "Eff Props: Flex %.1f MPa | Tens %.1f MPa | E %.0f MPa\n" +
                "Figure: %s (%.1f x %.1f x %.1f mm)\n" +
                "Recommended Wall: %.2f mm (Min Printable: %.2f mm)\n" +
                "Governing (%s): Safe %.1f N (%.2f kg) | Break %.1f N (%.2f kg)\n" +
                "Achieved SF: %.2fx (Target %.1fx) | Deflection: %.2f mm\n" +
                "Bend: %.1f N (%.2f kg) | Comp: %.1f N (%.2f kg) | Tens: %.1f N (%.2f kg)\n" +
                "%s%s",
                j.optString("resinName"), j.optDouble("deratingPct"), j.optDouble("hdtC"), j.optDouble("viscMpaS"),
                j.optDouble("effFlexMpa"), j.optDouble("effTensMpa"), j.optDouble("effModMpa"),
                j.optString("shapeName"), j.optDouble("spanMm"), j.optDouble("widthMm"), j.optDouble("heightMm"),
                lastRecWallMm, j.optDouble("minWallMm"),
                j.optString("govLabel"),
                j.optDouble("govSafeN"), j.optDouble("govSafeKg"),
                j.optDouble("govUltN"), j.optDouble("govUltKg"),
                j.optDouble("achievedSf"), j.optDouble("sfUsed"), j.optDouble("deflectionMm"),
                j.optDouble("bendSafeN"), j.optDouble("bendSafeKg"),
                j.optDouble("compSafeN"), j.optDouble("compSafeKg"),
                j.optDouble("tensSafeN"), j.optDouble("tensSafeKg"),
                j.optString("advice"), curveText
            )
            statusBanner.post {
                val (bg, fg) = when (status) {
                    "PASS" -> "#1E5631" to "#B9F6CA"
                    "MARGINAL" -> "#6B4B18" to "#FFE082"
                    else -> "#7A1F1F" to "#FFCDD2"
                }
                statusBanner.background = UiKit.roundBg(ctx, bg)
                statusBanner.setTextColor(Color.parseColor(fg))
                statusBanner.text = "$status — Safe: ${String.format(Locale.US, "%.1f N (%.2f kg)", j.optDouble("govSafeN"), j.optDouble("govSafeKg"))} | Rec Wall: ${String.format(Locale.US, "%.2f mm", lastRecWallMm)}"
                resultBox.text = txt
                if (readFromSelected) {
                    spanEd.setText(String.format(Locale.US, "%.1f", j.optDouble("spanMm")))
                    widthEd.setText(String.format(Locale.US, "%.1f", j.optDouble("widthMm")))
                    heightEd.setText(String.format(Locale.US, "%.1f", j.optDouble("heightMm")))
                    val si = j.optInt("shapeIdx", 0)
                    if (si in UiKit.SHAPE_NAMES.indices) shapeSp.setSelection(si)
                }
            }
            "Strength: $status — Safe ${String.format(Locale.US, "%.1f N (%.2f kg)", j.optDouble("govSafeN"), j.optDouble("govSafeKg"))}"
        }
    }

    fun writeProjectJson(root: JSONObject) {
        root.put("structural", JSONObject().apply {
            put("crealityPreset", crealitySp.selectedItemPosition)
            put("useBlend", useMixCb.isChecked)
            put("resinType", resinSp.selectedItemPosition)
            put("postCure", postCureSp.selectedItemPosition)
            put("loadDuration", loadDurSp.selectedItemPosition)
            put("serviceTempC", svcTempEd.text.toString().toIntOrNull() ?: 22)
            put("shape", shapeSp.selectedItemPosition)
            put("loadMode", loadSp.selectedItemPosition)
            put("orientation", orientSp.selectedItemPosition)
            put("spanMm", spanEd.text.toString().toDoubleOrNull() ?: 50.0)
            put("widthMm", widthEd.text.toString().toDoubleOrNull() ?: 30.0)
            put("heightMm", heightEd.text.toString().toDoubleOrNull() ?: 30.0)
            put("thicknessMm", wallEd.text.toString().toDoubleOrNull() ?: 2.5)
            put("targetLoadKg", targetKgEd.text.toString().toDoubleOrNull() ?: 2.0)
        })
    }

    fun applyProjectJson(root: JSONObject) {
        root.optJSONObject("structural")?.let { st ->
            st.optInt("crealityPreset", -1).takeIf { it in 0 until crealitySp.count }?.let { crealitySp.setSelection(it) }
            if (st.has("useBlend")) useMixCb.isChecked = st.optBoolean("useBlend", false)
            st.optInt("resinType", -1).takeIf { it in 0 until resinSp.count }?.let { resinSp.setSelection(it) }
            st.optInt("postCure", -1).takeIf { it in 0 until postCureSp.count }?.let { postCureSp.setSelection(it) }
            st.optInt("loadDuration", -1).takeIf { it in 0 until loadDurSp.count }?.let { loadDurSp.setSelection(it) }
            if (st.has("serviceTempC")) svcTempEd.setText(st.optInt("serviceTempC", 22).toString())
            st.optInt("shape", -1).takeIf { it in 0 until shapeSp.count }?.let { shapeSp.setSelection(it) }
            st.optInt("loadMode", -1).takeIf { it in 0 until loadSp.count }?.let { loadSp.setSelection(it) }
            st.optInt("orientation", -1).takeIf { it in 0 until orientSp.count }?.let { orientSp.setSelection(it) }
            if (st.has("spanMm")) spanEd.setText(String.format(Locale.US, "%.1f", st.optDouble("spanMm", 50.0)))
            if (st.has("widthMm")) widthEd.setText(String.format(Locale.US, "%.1f", st.optDouble("widthMm", 30.0)))
            if (st.has("heightMm")) heightEd.setText(String.format(Locale.US, "%.1f", st.optDouble("heightMm", 30.0)))
            if (st.has("thicknessMm")) wallEd.setText(String.format(Locale.US, "%.2f", st.optDouble("thicknessMm", 2.5)))
            if (st.has("targetLoadKg")) targetKgEd.setText(String.format(Locale.US, "%.2f", st.optDouble("targetLoadKg", 2.0)))
        }
    }
}

class CureTimeTabController(
    private val ctx: Context,
    private val onRunAsync: (() -> String) -> Unit,
    private val getActiveBlend: () -> ResinBlendSnapshot
) {
    private val crealitySp = UiKit.makeSpinner(ctx, UiKit.CREALITY_PRESETS_WITH_GENERIC, 1)
    private val useMixCb = UiKit.makeCheck(ctx, "Use Active Blend from Anti-Snap Tab", false)
    private val resinSp = UiKit.makeSpinner(ctx, UiKit.RESIN_NAMES, 0)
    private val pigmentSp = UiKit.makeSpinner(ctx, UiKit.PIGMENT_NAMES, 2)
    private val stationSp = UiKit.makeSpinner(ctx, UiKit.CURE_STATIONS, 0)
    private val uvMwEd = UiKit.makeNumEdit(ctx, "22.0")
    private val methodSp = UiKit.makeSpinner(ctx, UiKit.CURE_METHODS, 0)
    private val goalSp = UiKit.makeSpinner(ctx, UiKit.CURE_GOALS, 0)
    private val geomSp = UiKit.makeSpinner(ctx, UiKit.CURE_GEOMETRIES, 0)
    private val wallEd = UiKit.makeNumEdit(ctx, "0.0", "0 = Auto")
    private val tempEd = UiKit.makeNumEdit(ctx, "24", decimal = false)
    private val expMarginEd = UiKit.makeNumEdit(ctx, "0", decimal = false)

    private val statusBanner = TextView(ctx).apply {
        text = "Tap Calculate Average Cure Time"
        textSize = 12.5f
        setTypeface(null, Typeface.BOLD)
        gravity = Gravity.CENTER
        setPadding(UiKit.dp(ctx, 8), UiKit.dp(ctx, 6), UiKit.dp(ctx, 8), UiKit.dp(ctx, 6))
        background = UiKit.roundBg(ctx, "#2C3340")
        setTextColor(Color.WHITE)
    }
    private val resultBox = UiKit.makeResultBox(
        ctx,
        "Computes average 405 nm post-cure time, safe window before yellowing/cracking, Dry vs. Water-Submerged cure comparison, and 8-point NEON thickness curve."
    )

    fun buildView(): View {
        val scroll = ScrollView(ctx)
        val col = LinearLayout(ctx).apply { orientation = LinearLayout.VERTICAL }

        stationSp.onItemSelectedListener = object : android.widget.AdapterView.OnItemSelectedListener {
            override fun onItemSelected(parent: android.widget.AdapterView<*>?, view: View?, pos: Int, id: Long) {
                val defaults = floatArrayOf(22.0f, 14.0f, 8.0f, 4.5f, 3.5f)
                if (pos in defaults.indices) {
                    uvMwEd.setText(String.format(Locale.US, "%.1f", defaults[pos]))
                }
            }
            override fun onNothingSelected(parent: android.widget.AdapterView<*>?) {}
        }

        val card = UiKit.makeCard(ctx, "Average Post-Cure Time Engine (NEON + 3D Model Metrics)")
        card.addView(UiKit.makeLabeled(ctx, "Creality Resin Preset", crealitySp))
        card.addView(useMixCb)
        card.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "Generic Resin", resinSp),
            UiKit.makeLabeled(ctx, "Pigment / Color", pigmentSp)
        ))
        card.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "UV Cure Source", stationSp),
            UiKit.makeLabeled(ctx, "UV (mW/cm²)", uvMwEd)
        ))
        card.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "Cure Method", methodSp),
            UiKit.makeLabeled(ctx, "Target Goal", goalSp)
        ))
        card.addView(UiKit.makeLabeled(ctx, "Part Geometry Regime", geomSp))
        card.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "Wall mm (0=Auto)", wallEd),
            UiKit.makeLabeled(ctx, "Chamber (°C)", tempEd),
            UiKit.makeLabeled(ctx, "Exp Margin %", expMarginEd)
        ))
        card.addView(UiKit.makeRow(ctx, 6,
            UiKit.makeBtn(ctx, "Auto-Read Model", "#2C5B7C") { evaluate(true) },
            UiKit.makeBtn(ctx, "Calculate Cure Time", "#2B7A4B") { evaluate(false) }
        ))
        card.addView(statusBanner, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { topMargin = UiKit.dp(ctx, 6) })
        card.addView(resultBox, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { topMargin = UiKit.dp(ctx, 6) })
        col.addView(card)

        scroll.addView(col)
        return scroll
    }

    private fun evaluate(readSelected: Boolean) {
        val snap = getActiveBlend()
        val cIdx = crealitySp.selectedItemPosition
        val rIdx = resinSp.selectedItemPosition
        val useBlend = useMixCb.isChecked || snap.blendEnabled
        val pIdx = pigmentSp.selectedItemPosition
        val stIdx = stationSp.selectedItemPosition
        val uvMw = uvMwEd.text.toString().toFloatOrNull() ?: 22.0f
        val mIdx = methodSp.selectedItemPosition
        val gIdx = goalSp.selectedItemPosition
        val geomIdx = if (readSelected) 0 else geomSp.selectedItemPosition
        val wallMm = if (readSelected) 0.0f else (wallEd.text.toString().toFloatOrNull() ?: 0.0f)
        val tempC = tempEd.text.toString().toFloatOrNull() ?: 24.0f
        val expM = expMarginEd.text.toString().toFloatOrNull() ?: 0.0f

        onRunAsync {
            val j = JSONObject(
                NativeEngine.nativeEstimatePostCureTimeV2Json(
                    cIdx, rIdx, useBlend,
                    snap.b1Preset, snap.b1Pct, snap.b2Preset, snap.b2Pct, snap.b3Preset, snap.b3Pct,
                    pIdx, stIdx, uvMw, mIdx, gIdx, geomIdx, wallMm, tempC, expM, readSelected
                )
            )
            val risk = j.optString("risk", "LOW")
            val recStr = j.optString("recCureStr", "--")
            val waterLine = if (j.optBoolean("waterCompat", true)) j.optString("waterStr") else "INCOMPATIBLE (Water-Washable cracks!)"
            val cycles = j.optInt("cycles", 1)
            val cycleLine = if (cycles > 1) "$cycles cycles x ${j.optString("flipStr")} (cool 2 min between)"
                            else "Flip / Rotate every ${j.optString("flipStr")}"
            val curveArr = j.optJSONArray("curve")
            val curveText = buildString {
                if (curveArr != null) {
                    append("\n8-Point NEON Thickness -> Cure Time Curve:\n")
                    for (i in 0 until curveArr.length()) {
                        val pt = curveArr.getJSONObject(i)
                        append(String.format(Locale.US, " %4.1fmm: %4.1f min (%4.1f J)", pt.optDouble("w"), pt.optDouble("min"), pt.optDouble("j")))
                        if (i % 2 == 1) append("\n")
                    }
                }
            }
            val txt = String.format(
                Locale.US,
                "Resin: %s\nModel: %s\n" +
                "Regime: %s | Eff. Thick: %.1f mm | Psi %.2f (Shadow %.2fx)\n" +
                "UV: %.1f mW/cm² | Dose: %.2f J/cm² | Dp: %.3f mm | Yellowing: %.0f%%\n" +
                "Safe Window: %s – %s\nSchedule: %s\n" +
                "Dry Air: %s\nWater-Submerged: %s\nHeated (%.0f°C): %s\n%s%s",
                j.optString("resinName"), j.optString("modelTag"),
                j.optString("regime"), j.optDouble("effThickMm"), j.optDouble("psi"), j.optDouble("shadowMult"),
                j.optDouble("effUvMw"), j.optDouble("effDoseJ"), j.optDouble("effDp"), j.optDouble("yellowPct"),
                j.optString("safeMinStr"), j.optString("safeMaxStr"), cycleLine,
                j.optString("dryAirStr"), waterLine, j.optDouble("optTempC"), j.optString("heatedStr"),
                j.optString("advice"), curveText
            )
            statusBanner.post {
                val (bg, fg) = when (risk) {
                    "LOW" -> "#1E5631" to "#B9F6CA"
                    "MODERATE" -> "#6B4B18" to "#FFE082"
                    else -> "#7A1F1F" to "#FFCDD2"
                }
                statusBanner.background = UiKit.roundBg(ctx, bg)
                statusBanner.setTextColor(Color.parseColor(fg))
                statusBanner.text = "AVG CURE: $recStr ($risk RISK)"
                resultBox.text = txt
                if (readSelected) {
                    wallEd.setText("0.0")
                    geomSp.setSelection(0)
                }
            }
            "Post-Cure: $recStr ($risk risk)"
        }
    }

    fun applyDiyUvFromSimulator(uvMw: Float, turntable360: Boolean) {
        stationSp.setSelection(3) // DIY 405nm LED Lamp
        uvMwEd.post {
            uvMwEd.setText(String.format(Locale.US, "%.1f", uvMw.coerceIn(0.5f, 150.0f)))
            methodSp.setSelection(if (turntable360) 0 else 3)
            evaluate(false)
        }
    }

    fun writeProjectJson(root: JSONObject) {
        root.put("postCure", JSONObject().apply {
            put("crealityPreset", crealitySp.selectedItemPosition)
            put("useBlend", useMixCb.isChecked)
            put("resinType", resinSp.selectedItemPosition)
            put("pigment", pigmentSp.selectedItemPosition)
            put("uvStation", stationSp.selectedItemPosition)
            put("customUvMw", uvMwEd.text.toString().toDoubleOrNull() ?: 22.0)
            put("cureMethod", methodSp.selectedItemPosition)
            put("targetGoal", goalSp.selectedItemPosition)
            put("partGeometry", geomSp.selectedItemPosition)
            put("wallThicknessMm", wallEd.text.toString().toDoubleOrNull() ?: 0.0)
            put("chamberTempC", tempEd.text.toString().toDoubleOrNull() ?: 24.0)
            put("expMarginPct", expMarginEd.text.toString().toIntOrNull() ?: 0)
        })
    }

    fun applyProjectJson(root: JSONObject) {
        root.optJSONObject("postCure")?.let { pc ->
            pc.optInt("crealityPreset", -1).takeIf { it in 0 until crealitySp.count }?.let { crealitySp.setSelection(it) }
            if (pc.has("useBlend")) useMixCb.isChecked = pc.optBoolean("useBlend", false)
            pc.optInt("resinType", -1).takeIf { it in 0 until resinSp.count }?.let { resinSp.setSelection(it) }
            pc.optInt("pigment", -1).takeIf { it in 0 until pigmentSp.count }?.let { pigmentSp.setSelection(it) }
            pc.optInt("uvStation", -1).takeIf { it in 0 until stationSp.count }?.let { stationSp.setSelection(it) }
            if (pc.has("customUvMw")) uvMwEd.post { uvMwEd.setText(String.format(Locale.US, "%.1f", pc.optDouble("customUvMw", 22.0))) }
            pc.optInt("cureMethod", -1).takeIf { it in 0 until methodSp.count }?.let { methodSp.setSelection(it) }
            pc.optInt("targetGoal", -1).takeIf { it in 0 until goalSp.count }?.let { goalSp.setSelection(it) }
            pc.optInt("partGeometry", -1).takeIf { it in 0 until geomSp.count }?.let { geomSp.setSelection(it) }
            if (pc.has("wallThicknessMm")) wallEd.setText(String.format(Locale.US, "%.1f", pc.optDouble("wallThicknessMm", 0.0)))
            if (pc.has("chamberTempC")) tempEd.setText(String.format(Locale.US, "%.0f", pc.optDouble("chamberTempC", 24.0)))
            if (pc.has("expMarginPct")) expMarginEd.setText(pc.optInt("expMarginPct", 0).toString())
        }
    }
}

class UvSimTabController(
    private val ctx: Context,
    private val onRunAsync: (() -> String) -> Unit,
    private val onSyncToPostCureDiy: (Float, Boolean) -> Unit,
    private val onPushToExposure: (Float) -> Unit
) {
    private val overlayCb = UiKit.makeCheck(ctx, "Show 3D UV Light & Heatmap on Model", true)
    private val xEd = UiKit.makeNumEdit(ctx, "0.0")
    private val yEd = UiKit.makeNumEdit(ctx, "-65.0")
    private val zEd = UiKit.makeNumEdit(ctx, "95.0")
    private val wattsEd = UiKit.makeNumEdit(ctx, "6.0")
    private val beamEd = UiKit.makeNumEdit(ctx, "55", decimal = false)
    private val foilEd = UiKit.makeNumEdit(ctx, "15", decimal = false)
    private val turntableCb = UiKit.makeCheck(ctx, "360° Turntable Rotation Avg", false)
    private val shadowsCb = UiKit.makeCheck(ctx, "NEON Self-Shadow Raycast", true)
    private val statusBanner = TextView(ctx).apply {
        text = "Tap Run 3D UV Simulation"
        textSize = 12.5f
        setTypeface(null, Typeface.BOLD)
        gravity = Gravity.CENTER
        setPadding(UiKit.dp(ctx, 8), UiKit.dp(ctx, 6), UiKit.dp(ctx, 8), UiKit.dp(ctx, 6))
        background = UiKit.roundBg(ctx, "#2C2452")
        setTextColor(Color.parseColor("#DCD0FF"))
    }
    private val resultBox = UiKit.makeResultBox(
        ctx,
        "Simulates a 3D 405 nm UV light source at (X, Y, Z) overlapping your 3D model with NEON self-shadow raycasting and live OpenGL ES heatmap."
    )
    private var lastEffUvMw: Float = 4.5f
    private var lastTurntable: Boolean = false

    fun buildView(): View {
        val scroll = ScrollView(ctx)
        val col = LinearLayout(ctx).apply { orientation = LinearLayout.VERTICAL }

        overlayCb.setOnCheckedChangeListener { _, checked ->
            onRunAsync {
                NativeEngine.nativeSetUvOverlayVisible(checked)
                if (checked) "3D UV Light overlay enabled." else "3D UV Light overlay hidden."
            }
        }

        val card = UiKit.makeCard(ctx, "3D UV 405nm Light Source Simulator (NEON Raycast)")
        card.addView(overlayCb)
        card.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "Lamp X (mm)", xEd),
            UiKit.makeLabeled(ctx, "Lamp Y (mm)", yEd),
            UiKit.makeLabeled(ctx, "Lamp Z (mm)", zEd)
        ))
        card.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeBtn(ctx, "Top", "#293240") { setPosAndRun(0f, 0f, 120f) },
            UiKit.makeBtn(ctx, "Front 45°", "#293240") { setPosAndRun(0f, -75f, 85f) },
            UiKit.makeBtn(ctx, "Side", "#293240") { setPosAndRun(55f, 0f, 45f) },
            UiKit.makeBtn(ctx, "Corner", "#293240") { setPosAndRun(65f, -65f, 95f) }
        ))
        card.addView(UiKit.makeRow(ctx, 4,
            UiKit.makeLabeled(ctx, "UV Power (W)", wattsEd),
            UiKit.makeLabeled(ctx, "Beam ±deg", beamEd),
            UiKit.makeLabeled(ctx, "Foil Bounce %", foilEd)
        ))
        card.addView(UiKit.makeRow(ctx, 2, turntableCb, shadowsCb))
        card.addView(UiKit.makeRow(ctx, 6,
            UiKit.makeBtn(ctx, "Simulate 3D UV Source", "#5B3CA6") { runSim() }
        ))
        card.addView(UiKit.makeRow(ctx, 5,
            UiKit.makeBtn(ctx, "Sync -> Post-Cure (DIY Lamp)", "#2B7A4B") {
                onSyncToPostCureDiy(lastEffUvMw, lastTurntable)
            },
            UiKit.makeBtn(ctx, "Push UV -> Exposure", "#2F5D8C") {
                onPushToExposure(lastEffUvMw)
            }
        ))
        card.addView(statusBanner, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { topMargin = UiKit.dp(ctx, 6) })
        card.addView(resultBox, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { topMargin = UiKit.dp(ctx, 6) })
        col.addView(card)

        scroll.addView(col)
        return scroll
    }

    private fun setPosAndRun(x: Float, y: Float, z: Float) {
        xEd.setText(String.format(Locale.US, "%.1f", x))
        yEd.setText(String.format(Locale.US, "%.1f", y))
        zEd.setText(String.format(Locale.US, "%.1f", z))
        if (!overlayCb.isChecked) overlayCb.isChecked = true
        runSim()
    }

    private fun runSim() {
        val lx = xEd.text.toString().toFloatOrNull() ?: 0f
        val ly = yEd.text.toString().toFloatOrNull() ?: -65f
        val lz = zEd.text.toString().toFloatOrNull() ?: 95f
        val watts = wattsEd.text.toString().toFloatOrNull() ?: 6f
        val beam = beamEd.text.toString().toFloatOrNull() ?: 55f
        val foil = foilEd.text.toString().toFloatOrNull() ?: 15f
        val tt = turntableCb.isChecked
        val sh = shadowsCb.isChecked
        val ov = overlayCb.isChecked

        onRunAsync {
            val j = JSONObject(NativeEngine.nativeRunUvLightSimJson(lx, ly, lz, watts, beam, foil, tt, sh, ov))
            if (!j.optBoolean("ok", false)) {
                val err = j.optString("error", "No model")
                statusBanner.post {
                    statusBanner.text = err
                    resultBox.text = err
                }
                return@onRunAsync err
            }
            val eff = j.optDouble("effUvMw", 4.5).toFloat()
            val maxMw = j.optDouble("maxMw", 0.0)
            val shPct = j.optDouble("shadowPct", 0.0)
            val unif = j.optDouble("uniformityPct", 0.0)
            lastEffUvMw = eff
            lastTurntable = tt

            val txt = String.format(
                Locale.US,
                "Model: %s (%d tris, %.1f cm²)\n" +
                "Lamp: (%.1f, %.1f, %.1f) mm | Dist: %.1f mm\n" +
                "Effective DIY UV: %.1f mW/cm² (Avg %.1f | Lit %.1f | Peak %.1f)\n" +
                "Uniformity: %.0f%% | Shadowed (<1 mW): %.0f%%\n%s",
                j.optString("modelName"), j.optInt("tris"), j.optDouble("areaCm2"),
                j.optDouble("lampX"), j.optDouble("lampY"), j.optDouble("lampZ"), j.optDouble("distMm"),
                eff, j.optDouble("avgMw"), j.optDouble("litAvgMw"), maxMw,
                unif, shPct, j.optString("advice")
            )
            statusBanner.post {
                val (bg, fg, lbl) = when {
                    maxMw > 38.0 -> Triple("#7A1F1F", "#FFCDD2", String.format(Locale.US, "HOTSPOT %.1f mW/cm² — EFF %.1f mW", maxMw, eff))
                    shPct >= 35.0 -> Triple("#6B4B18", "#FFE082", String.format(Locale.US, "SHADOWED %.0f%% — EFF %.1f mW/cm²", shPct, eff))
                    else -> Triple("#1E5631", "#B9F6CA", String.format(Locale.US, "EFF DIY UV: %.1f mW/cm² (%.0f%% UNIF)", eff, unif))
                }
                statusBanner.background = UiKit.roundBg(ctx, bg)
                statusBanner.setTextColor(Color.parseColor(fg))
                statusBanner.text = lbl
                resultBox.text = txt
            }
            String.format(Locale.US, "UV Sim: %.1f mW/cm² effective (%.0f%% shadowed).", eff, shPct)
        }
    }

    fun writeProjectJson(root: JSONObject) {
        root.put("uvSim", JSONObject().apply {
            put("showOverlay", overlayCb.isChecked)
            put("lampPosX", xEd.text.toString().toDoubleOrNull() ?: 0.0)
            put("lampPosY", yEd.text.toString().toDoubleOrNull() ?: -65.0)
            put("lampPosZ", zEd.text.toString().toDoubleOrNull() ?: 95.0)
            put("lampOpticalWatts", wattsEd.text.toString().toDoubleOrNull() ?: 6.0)
            put("beamHalfAngleDeg", beamEd.text.toString().toDoubleOrNull() ?: 55.0)
            put("foilBouncePct", foilEd.text.toString().toIntOrNull() ?: 15)
            put("turntable360", turntableCb.isChecked)
            put("enableSelfShadows", shadowsCb.isChecked)
        })
    }

    fun applyProjectJson(root: JSONObject) {
        root.optJSONObject("uvSim")?.let { u ->
            if (u.has("showOverlay")) overlayCb.isChecked = u.optBoolean("showOverlay", false)
            if (u.has("lampPosX")) xEd.setText(String.format(Locale.US, "%.1f", u.optDouble("lampPosX", 0.0)))
            if (u.has("lampPosY")) yEd.setText(String.format(Locale.US, "%.1f", u.optDouble("lampPosY", -65.0)))
            if (u.has("lampPosZ")) zEd.setText(String.format(Locale.US, "%.1f", u.optDouble("lampPosZ", 95.0)))
            if (u.has("lampOpticalWatts")) wattsEd.setText(String.format(Locale.US, "%.1f", u.optDouble("lampOpticalWatts", 6.0)))
            if (u.has("beamHalfAngleDeg")) beamEd.setText(String.format(Locale.US, "%.0f", u.optDouble("beamHalfAngleDeg", 55.0)))
            if (u.has("foilBouncePct")) foilEd.setText(u.optInt("foilBouncePct", 15).toString())
            if (u.has("turntable360")) turntableCb.isChecked = u.optBoolean("turntable360", false)
            if (u.has("enableSelfShadows")) shadowsCb.isChecked = u.optBoolean("enableSelfShadows", true)
        }
    }
}

class ResinLabTabController(
    private val ctx: Context,
    private val antiSnapView: View,
    private val exposureView: View,
    private val strengthView: View,
    private val postCureView: View,
    private val uvSimView: View
) {
    private val subBtns = ArrayList<Button>()
    private val subViews = listOf(antiSnapView, exposureView, strengthView, postCureView, uvSimView)

    fun buildView(): View {
        val root = LinearLayout(ctx).apply { orientation = LinearLayout.VERTICAL }
        val bar = LinearLayout(ctx).apply {
            orientation = LinearLayout.HORIZONTAL
            setPadding(0, UiKit.dp(ctx, 2), 0, UiKit.dp(ctx, 4))
        }
        val labels = listOf("Anti-Snap", "Exp", "Strength", "Cure", "UV Sim")
        labels.forEachIndexed { idx, lbl ->
            val b = UiKit.makeBtn(ctx, lbl, "#232A35") { selectSub(idx) }
            b.textSize = 10.5f
            subBtns.add(b)
            bar.addView(b, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply {
                if (idx > 0) leftMargin = UiKit.dp(ctx, 3)
            })
        }
        root.addView(bar)

        val frame = FrameLayout(ctx)
        for (v in subViews) {
            frame.addView(v, FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT
            ))
        }
        root.addView(frame, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f))
        selectSub(0)
        return root
    }

    fun selectSub(idx: Int) {
        subViews.forEachIndexed { i, v -> v.visibility = if (i == idx) View.VISIBLE else View.GONE }
        subBtns.forEachIndexed { i, b ->
            val sel = (i == idx)
            b.background = UiKit.roundBg(ctx, if (sel) "#2F5D8C" else "#232A35", if (sel) "#66B2FF" else null)
            b.setTextColor(Color.parseColor(if (sel) "#FFFFFF" else "#B5C2D6"))
        }
    }
}
