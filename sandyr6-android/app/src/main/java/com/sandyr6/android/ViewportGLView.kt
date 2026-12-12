package com.sandyr6.android

import android.content.Context
import android.opengl.GLSurfaceView
import android.view.MotionEvent
import android.view.ScaleGestureDetector
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10
import kotlin.math.hypot

class ViewportGLView(
    context: Context,
    private val onSceneChanged: () -> Unit
) : GLSurfaceView(context) {

    enum class TouchTool { OrbitSelect, MultiSelect, AddSupport, DeleteSupport }

    var activeTool: TouchTool = TouchTool.OrbitSelect

    private var prevX = 0f
    private var prevY = 0f
    private var downX = 0f
    private var downY = 0f
    private var moved = false
    private var twoFinger = false

    private val scaleDetector = ScaleGestureDetector(context,
        object : ScaleGestureDetector.SimpleOnScaleGestureListener() {
            override fun onScale(detector: ScaleGestureDetector): Boolean {
                val factor = detector.scaleFactor
                queueEvent { NativeEngine.nativeZoom(factor) }
                requestRender()
                return true
            }
        })

    init {
        // Request OpenGL ES 3.0+ (Mali-G615 MC2 runs ES 3.2 natively)
        setEGLContextClientVersion(3)
        setEGLConfigChooser(8, 8, 8, 8, 24, 0)
        preserveEGLContextOnPause = true

        setRenderer(object : Renderer {
            override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
                NativeEngine.nativeOnSurfaceCreated()
            }
            override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
                NativeEngine.nativeOnSurfaceChanged(width, height)
            }
            override fun onDrawFrame(gl: GL10?) {
                NativeEngine.nativeOnDrawFrame()
            }
        })
        renderMode = RENDERMODE_WHEN_DIRTY
    }

    override fun onTouchEvent(ev: MotionEvent): Boolean {
        scaleDetector.onTouchEvent(ev)
        when (ev.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                downX = ev.x; downY = ev.y
                prevX = ev.x; prevY = ev.y
                moved = false; twoFinger = false
            }
            MotionEvent.ACTION_POINTER_DOWN -> {
                twoFinger = true
                prevX = (ev.getX(0) + ev.getX(1)) * 0.5f
                prevY = (ev.getY(0) + ev.getY(1)) * 0.5f
            }
            MotionEvent.ACTION_MOVE -> {
                if (ev.pointerCount >= 2) {
                    val cx = (ev.getX(0) + ev.getX(1)) * 0.5f
                    val cy = (ev.getY(0) + ev.getY(1)) * 0.5f
                    val dx = cx - prevX; val dy = cy - prevY
                    prevX = cx; prevY = cy
                    moved = true
                    queueEvent { NativeEngine.nativePan(dx, dy) }
                    requestRender()
                } else if (!twoFinger) {
                    val dx = ev.x - prevX; val dy = ev.y - prevY
                    if (hypot(ev.x - downX, ev.y - downY) > 12f) moved = true
                    prevX = ev.x; prevY = ev.y
                    if (moved) {
                        queueEvent { NativeEngine.nativeOrbit(dx, dy) }
                        requestRender()
                    }
                }
            }
            MotionEvent.ACTION_UP -> {
                if (!moved && !twoFinger) {
                    val tx = ev.x; val ty = ev.y
                    val tool = activeTool
                    queueEvent {
                        when (tool) {
                            TouchTool.OrbitSelect -> NativeEngine.nativeTapSelect(tx, ty, false)
                            TouchTool.MultiSelect -> NativeEngine.nativeTapSelect(tx, ty, true)
                            TouchTool.AddSupport -> NativeEngine.nativeTapManualSupport(tx, ty, false)
                            TouchTool.DeleteSupport -> NativeEngine.nativeTapManualSupport(tx, ty, true)
                        }
                        post { onSceneChanged() }
                    }
                    requestRender()
                }
            }
        }
        return true
    }
}
