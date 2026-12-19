package com.sandyr6.halotcompanion

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.DashPathEffect
import android.graphics.Paint
import android.graphics.Path
import android.util.AttributeSet
import android.view.View
import kotlin.math.max

data class TelemetrySample(
    val timestampMs: Long = 0L,
    val rttMs: Double = 0.0,
    val progressPercent: Double = 0.0,
    val zPosMm: Double = 0.0,
    val ledTempC: Double = 0.0,
    val hasZPos: Boolean = false,
    val hasLedTemp: Boolean = false
)

class TelemetrySparklineView @JvmOverloads constructor(
    context: Context,
    attrs: AttributeSet? = null
) : View(context, attrs) {

    private var samples: List<TelemetrySample> = emptyList()

    private val bgPaint = Paint().apply { color = Color.parseColor("#0D1117") }
    private val borderPaint = Paint().apply {
        color = Color.parseColor("#303846")
        style = Paint.Style.STROKE
        strokeWidth = 2f
    }
    private val gridPaint = Paint().apply {
        color = Color.parseColor("#222B38")
        style = Paint.Style.STROKE
        strokeWidth = 1.5f
        pathEffect = DashPathEffect(floatArrayOf(6f, 6f), 0f)
    }
    private val textPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        textSize = 26f
    }
    private val linePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = 4f
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
    }

    fun setSamples(list: List<TelemetrySample>) {
        samples = list
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val w = width.toFloat()
        val h = height.toFloat()
        if (w <= 4f || h <= 4f) return

        canvas.drawRect(1f, 1f, w - 1f, h - 1f, bgPaint)
        canvas.drawRect(1f, 1f, w - 1f, h - 1f, borderPaint)

        for (i in 1..3) {
            val y = h * i / 4f
            canvas.drawLine(8f, y, w - 8f, y, gridPaint)
        }

        val anyTemp = samples.any { it.hasLedTemp }
        val anyZ = samples.any { it.hasZPos }

        textPaint.color = Color.parseColor("#62D989")
        canvas.drawText("WiFi RTT (ms)", 16f, 30f, textPaint)
        textPaint.color = Color.parseColor("#4DDBD6")
        canvas.drawText(if (anyZ) "Z-Pos (mm)" else "Progress (%)", 215f, 30f, textPaint)
        if (anyTemp) {
            textPaint.color = Color.parseColor("#F5A623")
            canvas.drawText("LED Temp (C)", 410f, 30f, textPaint)
        }

        if (samples.size < 2) {
            textPaint.color = Color.parseColor("#8291A5")
            textPaint.textAlign = Paint.Align.CENTER
            canvas.drawText("Waiting for live telemetry...", w / 2f, h / 2f + 12f, textPaint)
            textPaint.textAlign = Paint.Align.LEFT
            return
        }

        val left = 12f
        val top = 42f
        val right = w - 12f
        val bottom = h - 12f
        val plotW = max(1f, right - left)
        val plotH = max(1f, bottom - top)
        val n = samples.size

        fun drawSeries(getter: (TelemetrySample) -> Double, minV: Double, maxV: Double, colorHex: String) {
            val hi = if (maxV - minV < 1e-3) minV + 1.0 else maxV
            val path = Path()
            for (i in 0 until n) {
                val x = left + (i.toFloat() / (n - 1).toFloat()) * plotW
                val v = getter(samples[i]).coerceIn(minV, hi)
                val ny = ((v - minV) / (hi - minV)).toFloat()
                val y = bottom - ny * plotH
                if (i == 0) path.moveTo(x, y) else path.lineTo(x, y)
            }
            linePaint.color = Color.parseColor(colorHex)
            canvas.drawPath(path, linePaint)
        }

        var maxRtt = 25.0
        var maxZ = 5.0
        for (s in samples) {
            maxRtt = max(maxRtt, s.rttMs)
            maxZ = max(maxZ, s.zPosMm)
        }

        if (anyTemp) drawSeries({ it.ledTempC }, 15.0, 60.0, "#F5A623")
        if (anyZ) drawSeries({ it.zPosMm }, 0.0, maxZ, "#4DDBD6")
        else drawSeries({ it.progressPercent }, 0.0, 100.0, "#4DDBD6")
        drawSeries({ it.rttMs }, 0.0, maxRtt, "#62D989")
    }
}
