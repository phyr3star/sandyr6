# Halot R6 Offline WiFi Companion (`halot-r6-companion`)

A standalone, **100% offline** native C++20 + Qt 6 companion application for controlling your **Creality Halot R6** MSLA resin printer over **local WiFi LAN (`ws://<printer-ip>:18188`)** and opening, inspecting, patching, and uploading **`.cxdlpv4`** slice files — with **zero Creality Cloud** and **zero internet access**.

Built for the same target hardware as STL-CLO: **Manjaro Linux / Wayfire Wayland**, **Intel Core i5-2520M (Sandy Bridge AVX 1.0, zero AVX2/FMA)**, and **10 GB DDR3 RAM**.

## Features
- **100% Offline Local-LAN Guard**: Strictly allows only RFC-1918 private LAN (`192.168.x.x`, `10.x.x.x`, `172.16–31.x.x`), link-local, and `127.0.0.1` loopback addresses — blocking any accidental external/cloud traffic.
- **Full `.cxdlpv4` Viewer, Integrity Verifier & Parameter Patcher**:
  - Open any `.cxdlpv4` file (from STL-CLO, Halot Box, Chitubox, or Lychee) via dialog, drag-and-drop, or CLI (`./build/halot-r6-companion file.cxdlpv4`).
  - Verifies **CRC-32/IEEE0** footer checksum, displays embedded `300×300` / `120×120` RGB565 touchscreen thumbnails, and decodes every `1620×2560` 7-bit grayscale RLE UV layer on demand with Play/Pause animation.
  - **Find Peak Peel Layer**: Scans every compressed layer offline to pinpoint the worst FEP vat-suction cross-section (`mm²` and `%` of LCD) and exact voxel resin volume (`mL`).
  - **Offline Parameter Patcher**: Adjust Normal Exposure, Bottom Exposure, Light-Off Delay, Lift Height, Lift Speed, and Retract Speed directly inside an existing `.cxdlpv4` file and save with a freshly recomputed **CRC-32/IEEE0** footer — no re-slicing needed!
- **Local WiFi Halot R6 Control (`ws://<ip>:18188`)**:
  - **Offline Discovery**: UDP subnet broadcast + fast local `/24` LAN `:18188` scanner (works even when dual-band routers filter UDP broadcasts).
  - **Pure RFC 6455 WebSocket Client** over `Qt6::Network` (`QTcpSocket`) with optional PIN/password authentication (`CMD_AUTH`).
  - **Live Telemetry & Job Control**: Layer progress, elapsed/remaining time, Z position, LED & vat temperatures, fan RPM, UV PWM, storage free/total, `Pause`, `Resume`, `Stop`.
  - **Continuous Back-and-Forth Telemetry (Zero Upload Required)**: Starts automatically on connect — exchanges bidirectional `CMD_TELEMETRY_SYNC` heartbeats + RFC 6455 Ping/Pong RTT latency (`ms`), WiFi RSSI (`dBm`), TX/RX packet counters, stale-link watch, auto-reconnect, live 60-sample sparkline graph (LED Temp, Z-Pos, RTT), and **Live Printer Parameter Sync (`CMD_SET_PRINT_PARAMS`)** to read/push exposure, lift, and UV PWM directly without uploading a file!
  - **Hardware & Maintenance**: Z-Axis manual jog (`±0.1 / ±1 / ±10 / +50 mm`, `Home Z`, `Stop Motor`), `Vat Clean` (`5–60 s`), `UV Screen Test`, `UV OFF`, and `/mnt/UDISK/` remote file manager (`Refresh`, `Start Print`, `Delete`).
  - **Direct Offline `.cxdlpv4` WiFi Upload**: Supports both **WebSocket Chunked Binary (`:18188`)** and **Local HTTP `POST /upload`**, with 1-click **Send & Start Print**.
  - **Raw WiFi JSON Console** + **Built-in Local Virtual Simulator (`127.0.0.1`)** for testing every workflow offline even when your Halot R6 is powered off.

## Build, Test & Run
```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure --verbose
./build/halot-r6-companion ../test-stls/test1.stl_0.05_1.8_2026_12_09_20_56_00.cxdlpv4
```
