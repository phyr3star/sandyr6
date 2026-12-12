package com.sandyr6.halotcompanion

object HalotNative {
    init {
        System.loadLibrary("sandyr6_companion_android")
    }

    @JvmStatic external fun hardwareSimdInfo(): String
    @JvmStatic external fun verifyDesKat(): Boolean
    @JvmStatic external fun computeHalotDesToken(password: String): String

    @JvmStatic external fun qCompress(data: ByteArray, level: Int): ByteArray?
    @JvmStatic external fun qUncompress(data: ByteArray): ByteArray?
    @JvmStatic external fun rawZlibCompress(data: ByteArray, level: Int): ByteArray?
    @JvmStatic external fun gzipCompress(data: ByteArray, level: Int): ByteArray?

    @JvmStatic external fun loadCxdlpv4(bytes: ByteArray, fileName: String): String
    @JvmStatic external fun loadCxdlpv4FromFile(path: String, displayName: String): String
    @JvmStatic external fun getLoadedFileSize(): Long
    @JvmStatic external fun readLoadedChunk(offset: Long, length: Int): ByteArray?
    @JvmStatic external fun renderThumbnailArgb(): IntArray?
    @JvmStatic external fun renderLayerArgb(layerIdx: Int, maxDim: Int): IntArray?
    @JvmStatic external fun getLayerMetaJson(layerIdx: Int): String
    @JvmStatic external fun scanPeakPeelJson(): String
    @JvmStatic external fun buildPatchedCxdlpv4(
        normalExp: Float,
        bottomExp: Float,
        lightOff: Float,
        liftHeight: Float,
        liftSpeed: Float,
        retractSpeed: Float
    ): ByteArray?
    @JvmStatic external fun savePatchedCxdlpv4ToFile(
        outPath: String,
        normalExp: Float,
        bottomExp: Float,
        lightOff: Float,
        liftHeight: Float,
        liftSpeed: Float,
        retractSpeed: Float
    ): Boolean
    @JvmStatic external fun getLoadedRawBytes(): ByteArray?
}
