package com.sandyr6.android

import android.content.Context
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.text.InputType
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.ArrayAdapter
import android.widget.Button
import android.widget.CheckBox
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.Spinner
import android.widget.TextView

object UiKit {
    val RESIN_NAMES = arrayOf(
        "Standard (1.10 g/mL)",
        "Plant-Based / Eco (1.08)",
        "ABS-Like (1.12)",
        "Water-Washable (1.11)",
        "Fast / 8K Rapid (1.09)",
        "Tough / Engineering (1.15)",
        "Flexible / TPU (1.14)",
        "Ceramic-Filled (1.45)",
        "Castable Jewelry (1.13)"
    )

    val PIGMENT_NAMES = arrayOf(
        "Clear / Translucent",
        "Light / White",
        "Standard Grey",
        "Dark / Black"
    )

    val CREALITY_RESINS = arrayOf(
        "Creality Standard UV (~280 mPa·s)",
        "Creality Standard Plus Rigid (~350)",
        "Creality Plant-Based PLA (~320)",
        "Creality Water-Washable (~260)",
        "Creality Water-Washable Plus (~280)",
        "Creality ABS-Like (~420)",
        "Creality ABS-Like 2.0 Tough (~500)",
        "Creality 8K High-Precision (~250)",
        "Creality Fast / High-Speed (~85)",
        "Creality Tough / Engineering (~480)",
        "Creality Flexible / TPU (~550)"
    )

    val CREALITY_PRESETS_WITH_GENERIC = arrayOf("Generic Chemistry") + CREALITY_RESINS

    val CAVITY_TYPES = arrayOf(
        "Solid Model",
        "Hollow + Drain Holes (-22%)",
        "Hollow UNVENTED Suction Cup (+55%!)"
    )

    val VAT_FILMS = arrayOf(
        "Standard FEP",
        "Worn / Cloudy FEP (+24%)",
        "nFEP / PFA (-18%)",
        "ACF Fast-Release (-28%)"
    )

    val SHAPE_NAMES = arrayOf(
        "Plate / Beam",
        "Cantilever Bracket",
        "Hollow Box",
        "Solid Cylinder / Rod",
        "Hollow Tube / Pipe",
        "Cone / Frustum",
        "Hollow Sphere / Dome",
        "Torus / Ring"
    )

    val LOAD_MODES = arrayOf("Bending", "Compression", "Tension", "Combined Worst-Case")
    val ORIENTATIONS = arrayOf("XY In-Plane (1.00x)", "Angled 45° (0.92x)", "Z Across Layers (0.82x)")
    val POST_CURE_STATES = arrayOf(
        "Green / Uncured (~40%)",
        "Standard UV Cure (100%)",
        "Optimal UV + Heat 50°C (+12%)",
        "Over-Cured Brittle (-10%, +SF)"
    )
    val LOAD_DURATIONS = arrayOf(
        "Short-Term Momentary (100%)",
        "Sustained Static Creep (-38%)",
        "Cyclic Fatigue (-42%)",
        "Impact / Drop Shock (Ductility)"
    )
    val CURE_STATIONS = arrayOf(
        "Creality UW-02 / UW-03 (22 mW/cm²)",
        "Standard 405nm Station (14 mW/cm²)",
        "Compact / Budget UV Box (8 mW/cm²)",
        "DIY 405nm LED Lamp (4.5 mW/cm²)",
        "Direct Sunlight (~3.5 mW/cm²)",
        "Custom UV Irradiance"
    )
    val CURE_METHODS = arrayOf(
        "Dry Air (Turntable)",
        "Submerged in Water (O2-Free)",
        "Heated UV Chamber (45–60°C)",
        "Stationary Lamp / Manual Flip"
    )
    val CURE_GOALS = arrayOf(
        "Balanced Everyday Cure (1.0x)",
        "Max Mechanical Strength (1.35x)",
        "Low-Yellowing / Cosmetic (0.78x)"
    )
    val CURE_GEOMETRIES = arrayOf(
        "Auto (From Selected 3D Model)",
        "Solid Part",
        "Hollow (With Drain Holes)",
        "Thin-Walled / Miniature (<2mm)",
        "Thick Structural (>8mm)"
    )
    val AXIS_NAMES = arrayOf("X Axis", "Y Axis", "Z Axis")

    fun dp(ctx: Context, v: Int): Int = (v * ctx.resources.displayMetrics.density).toInt()

    fun roundBg(ctx: Context, fillHex: String, strokeHex: String? = null, radiusDp: Int = 6): GradientDrawable =
        GradientDrawable().apply {
            cornerRadius = dp(ctx, radiusDp).toFloat()
            setColor(Color.parseColor(fillHex))
            if (strokeHex != null) setStroke(dp(ctx, 1), Color.parseColor(strokeHex))
        }

    fun makeCard(ctx: Context, title: String): LinearLayout =
        LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            background = roundBg(ctx, "#1B212B", "#2D3644")
            setPadding(dp(ctx, 9), dp(ctx, 7), dp(ctx, 9), dp(ctx, 9))
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { topMargin = dp(ctx, 6) }
            addView(TextView(ctx).apply {
                text = title
                textSize = 12f
                setTypeface(null, Typeface.BOLD)
                setTextColor(Color.parseColor("#9EC4F0"))
                setPadding(0, 0, 0, dp(ctx, 5))
            })
        }

    fun makeBtn(ctx: Context, label: String, bgHex: String = "#293240", onClick: () -> Unit): Button =
        Button(ctx).apply {
            text = label
            isAllCaps = false
            textSize = 11.5f
            setTextColor(Color.WHITE)
            background = roundBg(ctx, bgHex)
            setPadding(dp(ctx, 8), dp(ctx, 5), dp(ctx, 8), dp(ctx, 5))
            minHeight = dp(ctx, 34)
            minimumHeight = dp(ctx, 34)
            minWidth = 0
            minimumWidth = 0
            setOnClickListener { onClick() }
        }

    fun makeNumEdit(ctx: Context, initial: String, hintText: String = "", decimal: Boolean = true): EditText =
        EditText(ctx).apply {
            setText(initial)
            hint = hintText
            inputType = if (decimal) {
                InputType.TYPE_CLASS_NUMBER or InputType.TYPE_NUMBER_FLAG_DECIMAL or InputType.TYPE_NUMBER_FLAG_SIGNED
            } else {
                InputType.TYPE_CLASS_NUMBER or InputType.TYPE_NUMBER_FLAG_SIGNED
            }
            textSize = 12.5f
            setTextColor(Color.parseColor("#E6EDF7"))
            setHintTextColor(Color.parseColor("#6B7A8F"))
            background = roundBg(ctx, "#10141B", "#303846")
            setPadding(dp(ctx, 7), dp(ctx, 5), dp(ctx, 7), dp(ctx, 5))
            isSingleLine = true
        }

    fun makeSpinner(ctx: Context, items: Array<String>, selectedIdx: Int = 0): Spinner =
        Spinner(ctx).apply {
            background = roundBg(ctx, "#10141B", "#303846")
            adapter = object : ArrayAdapter<String>(ctx, android.R.layout.simple_spinner_item, items) {
                override fun getView(position: Int, convertView: View?, parent: ViewGroup): View {
                    val v = super.getView(position, convertView, parent) as TextView
                    v.setTextColor(Color.parseColor("#E6EDF7"))
                    v.textSize = 12f
                    v.setPadding(dp(ctx, 8), dp(ctx, 6), dp(ctx, 8), dp(ctx, 6))
                    return v
                }

                override fun getDropDownView(position: Int, convertView: View?, parent: ViewGroup): View {
                    val v = super.getDropDownView(position, convertView, parent) as TextView
                    v.setBackgroundColor(Color.parseColor("#1B212B"))
                    v.setTextColor(Color.parseColor("#E6EDF7"))
                    v.textSize = 12.5f
                    v.setPadding(dp(ctx, 10), dp(ctx, 9), dp(ctx, 10), dp(ctx, 9))
                    return v
                }
            }
            setSelection(selectedIdx.coerceIn(0, items.lastIndex))
        }

    fun makeCheck(ctx: Context, label: String, checked: Boolean): CheckBox =
        CheckBox(ctx).apply {
            text = label
            isChecked = checked
            textSize = 11.5f
            setTextColor(Color.parseColor("#DDE4EF"))
        }

    fun makeRow(ctx: Context, topDp: Int = 5, vararg views: View): LinearLayout =
        LinearLayout(ctx).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, dp(ctx, topDp), 0, 0)
            views.forEachIndexed { idx, v ->
                addView(v, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply {
                    if (idx > 0) leftMargin = dp(ctx, 5)
                })
            }
        }

    fun makeLabeled(ctx: Context, label: String, field: View): LinearLayout =
        LinearLayout(ctx).apply {
            orientation = LinearLayout.VERTICAL
            addView(TextView(ctx).apply {
                text = label
                textSize = 10.5f
                setTextColor(Color.parseColor("#9EB0C6"))
                setPadding(0, 0, 0, dp(ctx, 2))
            })
            addView(field)
        }

    fun makeResultBox(ctx: Context, initial: String): TextView =
        TextView(ctx).apply {
            text = initial
            textSize = 11.5f
            typeface = Typeface.MONOSPACE
            setTextColor(Color.parseColor("#CDE2F7"))
            background = roundBg(ctx, "#10141B", "#2A3444")
            setPadding(dp(ctx, 8), dp(ctx, 7), dp(ctx, 8), dp(ctx, 7))
        }
}
