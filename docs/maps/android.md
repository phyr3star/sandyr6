# Tier-2 Map: Android Modeler (`sandyr6-android/`)

Load with `docs/AI_MAP.md`. Target: arm64-v8a (ARMv8.2-A NEON), GLES 3.2, Android 15 16 KB ELF alignment.
- Core mirror: `app/src/main/cpp/core/` mirrors `src/core/` (`docs/maps/core.md`, including `bolt_factory.{hpp,cpp}`) + `neon_math.{hpp,cpp}` + `avx_math.hpp` alias.
- APK: `cd sandyr6-android && JAVA_HOME=/home/alia/Android/tools/jdk-17 ANDROID_HOME=/home/alia/Android/Sdk /home/alia/Android/tools/gradle-8.11.1/bin/gradle assembleDebug --no-daemon --offline`

## GLES 3.2 Renderer (`app/src/main/cpp/renderer/`)
- `gles3_viewport.hpp`, `gles3_viewport.cpp`: GLSL 300 es shaders, build-plate grid, GPU mesh/UV heatmap upload, orbit/pan/zoom camera, raycast selection, tap-add/delete support.

## JNI (`app/src/main/cpp/jni/`) & Host Tests (`tests/`)
- `native_bridge.cpp`: JNI bindings for Scene, primitives/bolts (`nativeAddBolt`), transforms, modifiers/CSG/Repair & Weld, Supports v3, `.sr6`/STL/OBJ/Halot R6 `.cxdlpv4` I/O, and Engineering Lab calculators.
- `tests/test_android_core.cpp`: Host NEON/mesh/bolt/slicer/supports/Lab/.sr6 tests.

## Kotlin UI (`app/src/main/java/com/sandyr6/android/`)
- `NativeEngine.kt`: JNI external declarations.
- `ViewportGLView.kt`: `GLSurfaceView` + touch gestures.
- `UiKit.kt`: shared UI presets & view factories.
- `MainActivity.kt`: Scene outliner, Transform/Create/Morphs/Slice tabs, `.sr6`/STL/OBJ/selected export.
- `CalculatorTabs.kt`: Supports/Anti-Snap, Print Estimate, Structural Strength, Post-Cure, and UV Sim controllers.
