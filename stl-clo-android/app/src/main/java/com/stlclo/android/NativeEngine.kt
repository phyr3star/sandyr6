package com.stlclo.android

object NativeEngine {
    init {
        System.loadLibrary("stlclo_android")
    }

    // OpenGL ES 3.2 Renderer lifecycle
    @JvmStatic external fun nativeOnSurfaceCreated()
    @JvmStatic external fun nativeOnSurfaceChanged(width: Int, height: Int)
    @JvmStatic external fun nativeOnDrawFrame()

    // Touch camera & picking
    @JvmStatic external fun nativeOrbit(dx: Float, dy: Float)
    @JvmStatic external fun nativePan(dx: Float, dy: Float)
    @JvmStatic external fun nativeZoom(scaleFactor: Float)
    @JvmStatic external fun nativeFrameAll()
    @JvmStatic external fun nativeTapSelect(x: Float, y: Float, secondary: Boolean): Long

    // Modeling, mm resizing, clipboard & undo/redo
    @JvmStatic external fun nativeAddPrimitive(kind: Int, xMm: Float, yMm: Float, zMm: Float): Long
    @JvmStatic external fun nativeResizeSelectedMm(axis: Int, targetMm: Float, uniform: Boolean): Boolean
    @JvmStatic external fun nativeCopy(): Boolean
    @JvmStatic external fun nativeCut(): Boolean
    @JvmStatic external fun nativePaste(inPlace: Boolean): Long
    @JvmStatic external fun nativeAutoCopyFillPlate(spacingMm: Float): String
    @JvmStatic external fun nativeUndo(): Boolean
    @JvmStatic external fun nativeRedo(): Boolean

    // v0.3 shape modifiers & Chitubox supports
    @JvmStatic external fun nativeApplyModifier(modId: Int, axis: Int, param1: Float, param2: Float): String
    @JvmStatic external fun nativeAutoSupports(preset: Int): String
    @JvmStatic external fun nativeCopySupportsStandalone(): String
    @JvmStatic external fun nativeMergeAndRepairSelected(): String
    @JvmStatic external fun nativeTapManualSupport(x: Float, y: Float, deleteMode: Boolean): Boolean

    // STL / Blender OBJ I/O & Halot R6 .cxdlpv4 Slicer
    @JvmStatic external fun nativeImportModel(path: String): String
    @JvmStatic external fun nativeExportStl(path: String): String
    @JvmStatic external fun nativeExportObj(path: String): String
    @JvmStatic external fun nativeSliceHalotR6(
        outPath: String, layerH: Float, expS: Float, botExpS: Float, botLayers: Int
    ): String
    @JvmStatic external fun nativeEstimateResinExposure(
        resinType: Int, densityGml: Float, pigment: Int, layerH: Float
    ): String
    @JvmStatic external fun nativeEstimateSupportThickness(
        resinType: Int, roomTempC: Float, vatFilm: Int, applyToSelected: Boolean
    ): String
    @JvmStatic external fun nativeEvaluateStructuralStrength(
        resinType: Int, shapeType: Int, loadMode: Int, wallMm: Float, targetKg: Float
    ): String
    @JvmStatic external fun nativeGetStatusSummary(): String
}
