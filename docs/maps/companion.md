# Tier-2 Map: Desktop & Android Companion (`sandyr6-companion*`)

Load with `docs/AI_MAP.md`. Protocol: Halot R6 `:18188` WS, DES-ECB (`a85e9d68`+`LowerKey`), 4-codec (`qCompress`/zlib/gzip/raw) on `START_FILE`/`START_DATA`/`CHECK_DATA`, strict RFC 1918 LAN guard.

## Desktop Companion (`sandyr6-companion/`)
Links `../src/core/avx_math`, `mesh`, `slicer_cxdlpv4`, `memory_budget` (AVX 1.0, `0` AVX2/FMA).
- `.cxdlpv4` (`src/`): `cxdlpv4_document.hpp`, `cxdlpv4_document.cpp` (load, RLE decode, peak-peel scan, patch + BE CRC-32).
- WebSocket/WiFi (`src/`): `halot_websocket.{hpp,cpp}`, `halot_wifi_client.{hpp,cpp}`, `halot_wifi_commands.cpp`.
- Qt6 GUI (`src/`): `main.cpp`, `companion_window.{hpp,cpp}`.
- Tests (`tests/`): `test_companion.cpp`.

## Android Companion (`sandyr6-companion-android/`)
APK: `cd sandyr6-companion-android && JAVA_HOME=/home/alia/Android/tools/jdk-17 ANDROID_HOME=/home/alia/Android/Sdk /home/alia/Android/tools/gradle-8.11.1/bin/gradle assembleDebug --no-daemon --offline`
- NEON C++/JNI (`app/src/main/cpp/`): `halot_neon_core.{hpp,cpp}`, `jni_bridge.cpp`, `tests/test_android_companion_core.cpp`.
- Kotlin (`app/src/main/java/com/sandyr6/halotcompanion/`): `HalotNative.kt`, `HalotWifiEngine.kt`, `MainActivity.kt`, `TelemetrySparklineView.kt`.
