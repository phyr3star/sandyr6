package com.sandyr6.android

object NativeEngine {
    init {
        System.loadLibrary("sandyr6_android")
    }

    // OpenGL ES 3.2 Renderer lifecycle
    @JvmStatic external fun nativeOnSurfaceCreated()
    @JvmStatic external fun nativeOnSurfaceChanged(width: Int, height: Int)
    @JvmStatic external fun nativeOnDrawFrame()

    // Touch camera, shading & picking
    @JvmStatic external fun nativeOrbit(dx: Float, dy: Float)
    @JvmStatic external fun nativePan(dx: Float, dy: Float)
    @JvmStatic external fun nativeZoom(scaleFactor: Float)
    @JvmStatic external fun nativeFrameAll()
    @JvmStatic external fun nativeSetShadingMode(mode: Int)
    @JvmStatic external fun nativeSetCameraPreset(preset: Int)
    @JvmStatic external fun nativeSetOverhangOverlay(enabled: Boolean, angleDeg: Float)
    @JvmStatic external fun nativeTapSelect(x: Float, y: Float, secondary: Boolean): Long

    // Scene outliner, delete, selection, clipboard & undo/redo
    @JvmStatic external fun nativeGetSceneObjectsJson(): String
    @JvmStatic external fun nativeDeleteSelected(): Boolean
    @JvmStatic external fun nativeDeleteObject(id: Long): Boolean
    @JvmStatic external fun nativeClearScene()
    @JvmStatic external fun nativeSelectObject(id: Long, secondary: Boolean)
    @JvmStatic external fun nativeToggleSelectObject(id: Long)
    @JvmStatic external fun nativeSelectAll()
    @JvmStatic external fun nativeClearSelection()
    @JvmStatic external fun nativeToggleVisible(id: Long): Boolean
    @JvmStatic external fun nativeGroupSelected(name: String): Long
    @JvmStatic external fun nativeUngroup(gid: Long): Boolean
    @JvmStatic external fun nativeUngroupSelected(): Boolean
    @JvmStatic external fun nativeSelectGroup(gid: Long, additive: Boolean)
    @JvmStatic external fun nativeSetGroupVisible(gid: Long, visible: Boolean): Boolean
    @JvmStatic external fun nativeRenameGroup(gid: Long, name: String): Boolean
    @JvmStatic external fun nativeAssignObjectGroup(objId: Long, targetGroupId: Long): Boolean
    @JvmStatic external fun nativeMoveObjectOrder(objId: Long, delta: Int): Boolean
    @JvmStatic external fun nativeMoveGroupOrder(gid: Long, delta: Int): Boolean
    @JvmStatic external fun nativeAddPrimitive(kind: Int, xMm: Float, yMm: Float, zMm: Float): Long
    @JvmStatic external fun nativeSetSelectedTransform(
        px: Float, py: Float, pz: Float,
        rx: Float, ry: Float, rz: Float,
        sx: Float, sy: Float, sz: Float
    ): Boolean
    @JvmStatic external fun nativeResizeSelectedMm(axis: Int, targetMm: Float, uniform: Boolean): Boolean
    @JvmStatic external fun nativeDropSelectedToBed(centerXY: Boolean): String
    @JvmStatic external fun nativeFitSelectedToHalotR6(): String
    @JvmStatic external fun nativeApplyTransformSelected(): String
    @JvmStatic external fun nativeCopy(): Boolean
    @JvmStatic external fun nativeCut(): Boolean
    @JvmStatic external fun nativePaste(inPlace: Boolean): Long
    @JvmStatic external fun nativeDuplicateSelected(): Int
    @JvmStatic external fun nativeAutoCopy(mode: Int, count: Int, cols: Int, rows: Int, spacingMm: Float): String
    @JvmStatic external fun nativeAutoCopyFillPlate(spacingMm: Float): String
    @JvmStatic external fun nativeUndo(): Boolean
    @JvmStatic external fun nativeRedo(): Boolean

    // Morphs, mesh ops, CSG & Chitubox supports
    @JvmStatic external fun nativeApplyModifier(modId: Int, axis: Int, param1: Float, param2: Float): String
    @JvmStatic external fun nativeCsgBoolean(opId: Int): String
    @JvmStatic external fun nativeAutoSupports(preset: Int): String
    @JvmStatic external fun nativeAutoSupportsCustom(
        preset: Int, zLiftMm: Float, overhangDeg: Float, densityPct: Float,
        topDia: Float, midDia: Float, botDia: Float, addRaft: Boolean, bracing: Boolean
    ): String
    @JvmStatic external fun nativeClearSupportsSelected(): String
    @JvmStatic external fun nativeCopySupportsStandalone(): String
    @JvmStatic external fun nativeMergeAndRepairSelected(): String
    @JvmStatic external fun nativeTapManualSupport(x: Float, y: Float, deleteMode: Boolean): Boolean

    // STL / Blender OBJ / .sr6 Project I/O & Halot R6 .cxdlpv4 Slicer
    @JvmStatic external fun nativeImportModel(path: String): String
    @JvmStatic external fun nativeExportStl(path: String): String
    @JvmStatic external fun nativeExportObj(path: String): String
    @JvmStatic external fun nativeCountSelectionAttachedSupports(): Int
    @JvmStatic external fun nativeExportSelectedStl(path: String, includeAttachedSupports: Boolean): String
    @JvmStatic external fun nativeExportSelectedObj(path: String, includeAttachedSupports: Boolean): String
    @JvmStatic external fun nativeSaveProjectSr6(path: String, settingsJson: String): String
    @JvmStatic external fun nativeLoadProjectSr6(path: String): String
    @JvmStatic external fun nativeSliceHalotR6(
        outPath: String, layerH: Float, expS: Float, botExpS: Float, botLayers: Int
    ): String
    @JvmStatic external fun nativeSliceHalotR6Full(
        outPath: String, layerH: Float, expS: Float, botExpS: Float, botLayers: Int,
        lightOffS: Float, liftH: Float, liftSpd: Float
    ): String

    // Expanded Estimate, Anti-Snap Supports & Structural Strength JSON Calculators
    @JvmStatic external fun nativeGetPrintEstimateJson(
        layerH: Float, expS: Float, botExpS: Float, botLayers: Int,
        lightOffS: Float, liftH: Float, liftSpd: Float, densityGml: Float, costPerLiter: Float
    ): String
    @JvmStatic external fun nativeEstimateResinExposureV2Json(
        crealityPreset: Int, resinType: Int,
        blendEnabled: Boolean,
        b1Preset: Int, b1Pct: Float,
        b2Preset: Int, b2Pct: Float,
        b3Preset: Int, b3Pct: Float,
        densityGml: Float, pigment: Int, layerH: Float,
        tempC: Float, humidityPct: Float, uvMw: Float,
        vatFilm: Int, fepAgePrints: Int, lcdAgeHours: Int,
        applyToSlicer: Boolean
    ): String
    @JvmStatic external fun nativeEstimateResinExposureJson(
        resinType: Int, densityGml: Float, pigment: Int, layerH: Float,
        tempC: Float, uvMw: Float, applyToSlicer: Boolean
    ): String
    @JvmStatic external fun nativeEstimateResinExposure(
        resinType: Int, densityGml: Float, pigment: Int, layerH: Float
    ): String
    @JvmStatic external fun nativeEstimateSupportThicknessV2Json(
        crealityPreset: Int, resinType: Int,
        blendEnabled: Boolean,
        b1Preset: Int, b1Pct: Float,
        b2Preset: Int, b2Pct: Float,
        b3Preset: Int, b3Pct: Float,
        roomTempC: Float, humidityPct: Float,
        vatFilm: Int, fepAgePrints: Int,
        pigment: Int, cavityType: Int,
        tiltDeg: Float, expMarginPct: Float,
        applyToSelected: Boolean
    ): String
    @JvmStatic external fun nativeEstimateSupportThicknessJson(
        resinType: Int, roomTempC: Float, vatFilm: Int, applyToSelected: Boolean
    ): String
    @JvmStatic external fun nativeEstimateSupportThickness(
        resinType: Int, roomTempC: Float, vatFilm: Int, applyToSelected: Boolean
    ): String
    @JvmStatic external fun nativeEvaluateStructuralStrengthV2Json(
        crealityPreset: Int, resinType: Int,
        blendEnabled: Boolean,
        b1Preset: Int, b1Pct: Float,
        b2Preset: Int, b2Pct: Float,
        b3Preset: Int, b3Pct: Float,
        postCure: Int, loadDuration: Int,
        svcTempC: Float, printTempC: Float, humidityPct: Float,
        shapeType: Int, loadMode: Int, orientMode: Int,
        spanMm: Float, widthMm: Float, heightMm: Float, wallMm: Float, targetKg: Float, fromSelected: Boolean
    ): String
    @JvmStatic external fun nativeEvaluateStructuralStrengthJson(
        resinType: Int, shapeType: Int, loadMode: Int, orientMode: Int,
        spanMm: Float, widthMm: Float, heightMm: Float, wallMm: Float,
        targetKg: Float, fromSelected: Boolean
    ): String
    @JvmStatic external fun nativeEvaluateStructuralStrength(
        resinType: Int, shapeType: Int, loadMode: Int, wallMm: Float, targetKg: Float
    ): String
    @JvmStatic external fun nativeEstimatePostCureTimeV2Json(
        crealityPreset: Int, resinType: Int,
        blendEnabled: Boolean,
        b1Preset: Int, b1Pct: Float,
        b2Preset: Int, b2Pct: Float,
        b3Preset: Int, b3Pct: Float,
        pigment: Int, uvStation: Int, customUvMw: Float,
        cureMethod: Int, targetGoal: Int, partGeom: Int,
        wallMm: Float, chamberTempC: Float, expMarginPct: Float,
        readSelectedModel: Boolean
    ): String
    @JvmStatic external fun nativeRunUvLightSimJson(
        lampX: Float, lampY: Float, lampZ: Float,
        watts: Float, beamDeg: Float, foilPct: Float,
        turntable360: Boolean, shadows: Boolean, showOverlay: Boolean
    ): String
    @JvmStatic external fun nativeSetUvOverlayVisible(visible: Boolean)
    @JvmStatic external fun nativeGetStatusSummary(): String
}
