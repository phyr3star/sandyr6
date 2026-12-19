# 11 — Halot R6 Local WiFi Companion, RFC 6455 WebSockets, DES Auth, and Hardware CRC-32

This chapter is a ground-up technical walkthrough of **SandyR6 Companion v0.6rc** — the 100% offline local-LAN desktop tool (and its Android NEON core) that inspects Creality Halot R6 `.cxdlpv4` slice files, patches print parameters in-place without re-slicing, streams live printer telemetry over local WiFi port `:18188`, and uploads `.cxdlpv4` jobs directly to the printer with zero cloud servers.

We cover every source file in the companion stack:
1. `sandyr6-companion/CMakeLists.txt` (lines 1–94) & `sandyr6-companion/src/main.cpp` (lines 1–33)
2. `sandyr6-companion/src/halot_websocket.{hpp,cpp}` (77 + 349 lines) — zero-dependency RFC 6455 WebSocket client over raw TCP
3. `sandyr6-companion/src/halot_wifi_client.{hpp,cpp}` (361 + 2,317 lines) — RFC-1918 LAN guard, UDP/TCP discovery, FIPS 46-3 DES auth, Creality `:18188` telemetry/control/upload protocol, and built-in `127.0.0.1` Virtual Simulator
4. `sandyr6-companion/src/cxdlpv4_document.{hpp,cpp}` (98 + 384 lines) — offline `.cxdlpv4` parser, zero-framebuffer RLE peak-peel scanner, and CRC-preserving patcher
5. `sandyr6-companion-android/app/src/main/cpp/halot_neon_core.cpp` (lines 203–294, 452–472) — ARMv8 hardware IEEE 802.3 CRC-32 (`__crc32d`/`__crc32b`) vs. Castagnoli (`__crc32cd`/`__crc32cb`) and runtime self-verification
6. `sandyr6-companion/src/companion_window.{hpp,cpp}` (213 + 1,689 lines) — desktop GUI, `TelemetryGraphWidget`, Remaining-Time-Referenced `PRINTING` Elapsed Timer state machine, and enlarged live miniature/slice viewer

> **Prerequisite assumption:** This guide assumes you only know **basic C** (bytes, `uint8_t`/`uint32_t`, bitshifts `<<`/`>>`, bitwise `&`/`|`/`^`, pointers, `struct`s, loops, and functions). Every C++20, Qt6, networking, cryptography, and binary-protocol concept is explained from first principles.

---

## 1. Architecture Overview & Build System (`CMakeLists.txt` & `main.cpp`)

### 1.1 Big-Picture Data Flow

```text
  Local .cxdlpv4 file on disk
        │
        ▼
  Cxdlpv4Document (cxdlpv4_document.cpp)
    • Verifies Big-Endian CRC-32/IEEE0 footer
    • Decodes 300x300 RGB565 touchscreen thumbnails
    • Lazy-decodes 7-bit RLE UV slices on demand
    • Scans peak FEP peel suction area directly over RLE bytes
    • Patches exposures / lift speeds in-place & recomputes CRC-32
        │
        ▼
  CompanionWindow (companion_window.cpp — Qt6 GUI)
    • Left Pane:  .cxdlpv4 inspector, 1620x2560 UV mask scrubber, patcher
    • Right Pane: Hero Print HUD, Ref-Rem Elapsed Timer, 196x196 Live Miniature+Slice,
                  TelemetryGraphWidget, Live Param Sync, On-Printer Files, Raw JSON Log
        │
        ▼
  HalotWifiClient (halot_wifi_client.cpp)
    • Offline RFC-1918 LAN Guard (blocks public IPs/hostnames)
    • UDP Broadcast + /24 TCP :18188 LAN Discovery
    • Creality DES-CBC Token ("a85e9d68" + LowerKey)
    • GET_PRINT_STATUS polling, PRINT_PARA_SET live tuning, START_FILE chunked upload
        │
        ▼
  HalotWebSocket (halot_websocket.cpp)
    • Raw QTcpSocket -> HTTP/1.1 101 Upgrade -> RFC 6455 masked frames
        │
        ├──────────────────────────────┐
        ▼                              ▼
  Real Creality Halot R6        HalotR6SimulatorServer
  ws://192.168.x.x:18188/       ws://127.0.0.1:18188/ (built-in offline test server)
```

### 1.2 Reusing the SandyR6 Core Library (`sandyr6-companion/CMakeLists.txt`)

Open `sandyr6-companion/CMakeLists.txt` (lines 1–94). Notice how the companion app does **not** duplicate the `.cxdlpv4` RLE decoder or CRC-32 math from the main SandyR6 CAD application. Instead, lines 31–46 build a static library `sandyr6_companion_core` that compiles four shared core files directly from `../src/core/`:
- `../src/core/avx_math.{hpp,cpp}` — SIMD math & CPU detection
- `../src/core/memory_budget.{hpp,cpp}` — 10 GB DDR3 RAM guard & human-readable byte formatting (`MemoryBudget::format_bytes`)
- `../src/core/mesh.{hpp,cpp}` — mesh container types
- `../src/core/slicer_cxdlpv4.{hpp,cpp}` — `HalotR6Profile`, `Cxdlpv4FileInfo`, `cxdlpv4_crc32_ieee0()`, `decode_cxdlp_preview_rle()`, and `decode_cxdlp_layer_rle()`

Key CMake details for C programmers:
- **`CMAKE_CXX_STANDARD 20` & `CMAKE_AUTOMOC ON` (lines 4–7):** Enables C++20 and automatically runs Qt's Meta-Object Compiler (`moc`) on every class containing `Q_OBJECT`. In C, if you want an event callback, you manually pass a function pointer `void (*callback)(void* user_data, int value)`. Qt's **Signals and Slots** system is a type-safe C++ version of callbacks: `moc` generates hidden dispatch tables so `connect(sender, &Sender::signal_name, receiver, &Receiver::slot_name)` wires events together cleanly, and automatically disconnects them if either object is destroyed (eliminating dangling callback pointers!).
- **`find_package(Qt6 REQUIRED COMPONENTS Widgets Network)` (line 12):** Notice what is **absent**: `Qt6::WebSockets` is *not* required! Many Linux distributions split Qt WebSockets into a separate optional package. By writing `HalotWebSocket` directly on top of `Qt6::Network`'s `QTcpSocket`, SandyR6 Companion builds cleanly with zero extra dependencies.
- **Sandy Bridge Guardrails (lines 17–28):** Just like the main app, `-march=sandybridge -mavx -msse4.2 -mpopcnt -mno-avx2 -mno-fma` ensures the binary never emits AVX2 or FMA instructions that would crash a 2nd-gen Intel Core i5-2520M with `SIGILL`.
- **Headless Unit & Loopback Test Binary (lines 83–91):** `sandyr6_companion_tests` links only against `sandyr6_companion_core`, `Qt6::Core`, and `Qt6::Network` — no display server needed! It can spin up `HalotR6SimulatorServer` on `127.0.0.1` and test real WebSocket handshakes, DES authentication, and compressed file uploads in CI.

### 1.3 Entry Point (`sandyr6-companion/src/main.cpp`)

Lines 9–33 of `main.cpp` perform four essential Linux setup steps before showing `CompanionWindow`:
1. **`setenv("QT_QPA_PLATFORM", "wayland;xcb", 0)` (lines 10–12):** If the user hasn't explicitly set `QT_QPA_PLATFORM`, prefer native Wayland and fall back to X11 (`xcb`). The final `0` argument means "do not overwrite if already set."
2. **`std::setlocale(LC_NUMERIC, "C")` (line 15):** Critical for `.cxdlpv4` and JSON! On European locales (e.g., `es_ES` or `de_DE`), C's `snprintf`/`strtod` formats decimals with commas (`"2,5"` instead of `"2.5"`), which produces invalid JSON and corrupts float parsing. Forcing the `"C"` numeric locale guarantees `.` is always the decimal point.
3. **Organization & Desktop Metadata (lines 16–20):** Sets `QOrganizationName("sandyr6")` and `QApplicationName("sandyr6-companion")` so `QSettings` saves your last printer IP, port, password, and folder cleanly in `~/.config/sandyr6/sandyr6-companion.conf`.
4. **Command-Line File Opening (lines 25–30):** If launched as `sandyr6-companion /path/to/model.cxdlpv4` (or via file-manager double-click), it immediately loads the file via `win.open_cxdlpv4_path(p)`.

---

## 2. Raw TCP Sockets, HTTP Upgrade, and RFC 6455 WebSockets (`halot_websocket.{hpp,cpp}`)

The Creality Halot R6 runs an embedded WebSocket server on **TCP port `18188`** (`ws://<printer-ip>:18188/`). If you only know C, what actually happens on the wire when your computer talks to a WebSocket server?

### 2.1 TCP Is a Byte Stream — Not a Message Queue!

Think of a **TCP socket** like a Unix pipe (`pipe()`) stretched across WiFi. If the printer calls `send()` with a 200-byte JSON message, your computer's OS kernel might hand you:
- 73 bytes in the first `read()`, and 127 bytes 5 milliseconds later; **or**
- Two complete messages glued together (400 bytes) in a single `read()`!

TCP guarantees that every byte arrives **in order and without corruption**, but it has **no concept of message boundaries**. That is why **WebSockets (RFC 6455)** exist: they wrap each message in a tiny binary header containing its exact byte length, so the receiver knows precisely where one message ends and the next begins.

In `HalotWebSocket` (`halot_websocket.hpp`, lines 65–74), every incoming TCP chunk is appended to a persistent byte buffer:
```cpp
QTcpSocket* socket_ = nullptr; // Non-blocking TCP socket managed by Qt's event loop
QByteArray rx_buf_;            // Accumulates raw bytes until a full HTTP header or WS frame arrives
QByteArray frag_buf_;          // Accumulates multi-frame fragmented WebSocket messages
quint8 frag_opcode_ = 0;       // Remembers whether a fragmented message is Text (1) or Binary (2)
```
Whenever the OS kernel notifies Qt that new bytes arrived from WiFi, `QTcpSocket` emits `readyRead`, which invokes `on_tcp_ready_read()` (`halot_websocket.cpp`, lines 168–176):
```cpp
void HalotWebSocket::on_tcp_ready_read() {
    rx_buf_.append(socket_->readAll());
    if (state_ == State::Handshaking) {
        process_handshake();
    }
    if (state_ == State::Connected) {
        process_frames();
    }
}
```
Notice why both `if` blocks run sequentially (not `else if`)! If the printer sends its HTTP `101 Switching Protocols` response and its very first WebSocket frame inside the *same* TCP packet, `process_handshake()` strips the HTTP header, flips `state_` to `State::Connected`, and `process_frames()` immediately parses the leftover WebSocket bytes in `rx_buf_`.

### 2.2 Step 1: The HTTP/1.1 WebSocket Upgrade Handshake

A WebSocket connection always begins as an ordinary plain-text **HTTP/1.1** request asking the server to switch protocols. Look at `on_tcp_connected()` (`halot_websocket.cpp`, lines 123–143):

1. **Generate a 16-byte random nonce** (`nonce[0..15]`) and Base64-encode it into `Sec-WebSocket-Key` (lines 126–130).
2. **Precompute the expected server proof (`expected_accept_`)** (line 131):
   ```cpp
   // RFC 6455 standard magic GUID string
   constexpr const char* kWsMagicGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
   expected_accept_ = QCryptographicHash::hash(ws_key + kWsMagicGuid, QCryptographicHash::Sha1).toBase64();
   ```
   Why does RFC 6455 do this? Not for encryption (plain `ws://` is unencrypted on your local LAN), but as a **sanity check** proving the server really speaks WebSockets and isn't an accidental HTTP web server or misconfigured proxy echoing cached pages!
3. **Send the HTTP Upgrade request** (lines 133–142), terminated by the blank line `\r\n\r\n`:
   ```http
   GET / HTTP/1.1\r\n
   Host: 192.168.1.100:18188\r\n
   Upgrade: websocket\r\n
   Connection: Upgrade\r\n
   Sec-WebSocket-Key: <24-char Base64 nonce>\r\n
   Sec-WebSocket-Version: 13\r\n
   User-Agent: SandyR6-HalotR6-Companion/0.5\r\n
   \r\n
   ```
4. **Verify the server reply** in `process_handshake()` (lines 178–223):
   - Wait until `rx_buf_.indexOf("\r\n\r\n")` succeeds (aborting if > 8,192 bytes arrive with no header end, protecting against junk streams).
   - Confirm line 0 contains `" 101"` (`HTTP/1.1 101 Switching Protocols`).
   - Scan each `Key: Value` header case-insensitively for `sec-websocket-accept` and verify `v == expected_accept_`.
   - Stop the 6,000 ms `handshake_timer_`, transition to `State::Connected`, and `emit connected()`.

### 2.3 Step 2: RFC 6455 WebSocket Frame Bit Layout (From Raw C Bytes!)

Once upgraded, every message sent in either direction is wrapped in a binary **RFC 6455 frame**. Here is the exact bit-level wire diagram:

```text
 0                   1                   2                   3
 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
+-+-+-+-+-------+-+-------------+-------------------------------+
|F|R|R|R| opcode|M| Payload len |    Extended payload length    |
|I|S|S|S|  (4)  |A|     (7)     |             (16/64)           |
|N|V|V|V|       |S|             |   (if payload len==126/127)   |
| |1|2|3|       |K|             |                               |
+-+-+-+-+-------+-+-------------+ - - - - - - - - - - - - - - - +
|     Extended payload length continued, if payload len == 127  |
+ - - - - - - - - - - - - - - - +-------------------------------+
|                               |Masking-key, if MASK set to 1  |
+-------------------------------+-------------------------------+
| Masking-key (continued)       |          Payload Data         |
+-------------------------------- - - - - - - - - - - - - - - - +
:                     Payload Data continued ...                :
+---------------------------------------------------------------+
```

Let's decode every single bit using pure C bitmasks, exactly as `process_frames()` (`halot_websocket.cpp`, lines 225–308) and `write_client_frame()` (lines 310–347) do!

#### Byte 0 (`b0`): `FIN` + `RSV` + `opcode`
```c
const bool   fin    = (b0 & 0x80u) != 0; // Bit 7 (1000_0000): 1 = final fragment of message
const uint8_t opcode = b0 & 0x0Fu;       // Bits 0..3 (0000_1111): frame type
```
| Opcode | Hex | Meaning | Used in SandyR6 Companion |
|---|---|---|---|
| Continuation | `0x00` | Next chunk of a fragmented message | Appended to `frag_buf_` until `FIN == 1` |
| Text | `0x01` | UTF-8 text payload | JSON commands (`GET_PRINT_STATUS`, `START_FILE`, etc.) |
| Binary | `0x02` | Raw binary payload | `.cxdlpv4` upload chunks (and some firmware JSON replies!) |
| Close | `0x08` | Graceful close control frame | Echoes `0x08` Close frame & disconnects |
| Ping | `0x09` | Keepalive probe (max 125 B) | Auto-replied with `0x0A` Pong echoing payload |
| Pong | `0x0A` | Keepalive reply | Emits `pong_received()` for RTT latency calculation |

So a complete (unfragmented) Text frame always starts with `b0 = 0x80 | 0x01 = 0x81`, and a complete Binary frame starts with `b0 = 0x80 | 0x02 = 0x82`.

#### Byte 1 (`b1`): `MASK` + 7-bit Payload Length
```c
const bool    masked = (b1 & 0x80u) != 0; // Bit 7: MUST be 1 for Client->Server, 0 for Server->Client
uint64_t      len    = b1 & 0x7Fu;        // Bits 0..6 (0..127)
```
RFC 6455 encodes variable lengths compactly in **Big-Endian (network byte order — most-significant byte first)**:
- **`0 <= len <= 125`**: The 7-bit field *is* the exact payload length. Header length before mask = 2 bytes.
- **`len == 126`**: The next **2 bytes** (`off`, `off+1`) hold an unsigned 16-bit Big-Endian length (`126 .. 65,535`):
  ```c
  len = ((uint64_t)rx_buf[2] << 8) | (uint64_t)rx_buf[3];
  ```
- **`len == 127`**: The next **8 bytes** (`off .. off+7`) hold an unsigned 64-bit Big-Endian length (`65,536 .. 2^63-1`):
  ```c
  len = 0;
  for (int k = 0; k < 8; ++k) {
      len = (len << 8) | (uint64_t)(uint8_t)rx_buf[off + k];
  }
  ```
- **DoS safety check (line 249):** `if (len > 32ull * 1024ull * 1024ull)` aborts immediately so a corrupted length header can never trigger an out-of-memory allocation.

#### The 4-Byte XOR Masking Key (Client → Server)
RFC 6455 mandates that **every frame sent by a client MUST set `MASK = 1`** (`0x80u | ...`) and include a fresh 4-byte random key `mask[0..3]` immediately before the payload. Each payload byte `i` is XORed with `mask[i % 4]`:
```c
// Because i % 4 is identical to i & 3 for unsigned integers (4 is a power of 2!):
frame[base + i] = payload[i] ^ mask[i & 3];
```
Why XOR? Because XOR is its own inverse: `(A ^ M) ^ M == A`. The server reads the 4-byte mask from the header and runs the exact same loop to recover the original bytes. (Again, this is **not** encryption — the key sits right in the header! It prevents hostile browser scripts from poisoning old transparent HTTP proxies with crafted bytes.)

#### Zero-Extra-RAM Single-Frame Binary Streaming (`begin_binary_stream` / `write_binary_stream_chunk`)
Look at lines 79–121 of `halot_websocket.cpp`. If you ever want to stream a 50 MB file inside a *single* RFC 6455 Binary frame without allocating a second 50 MB buffer in RAM:
1. `begin_binary_stream(total_size, out_mask)` writes just the 14-byte header (`0x82`, `0x80 | 127`, 8-byte Big-Endian `total_size`, 4-byte random `out_mask`).
2. `write_binary_stream_chunk(data, len, stream_offset, mask)` masks each chunk using `mask[(stream_offset + i) & 3u]` so the XOR phase stays seamlessly aligned across chunk boundaries!
3. `bytes_to_write()` exposes `socket_->bytesToWrite()` so the sender can apply **TCP backpressure** (pausing if > 256 KB is still queued in the kernel socket buffer on slow 2.4 GHz WiFi).

---

## 3. The 100% Offline RFC-1918 Local-LAN Guard & LAN Discovery (`halot_wifi_client.cpp`)

A core design promise of SandyR6 Companion is **zero cloud telemetry, zero Creality Cloud servers, and zero outbound internet traffic**. Even if a user accidentally types a public domain or public IP address into the IP field, `HalotWifiClient::connect_to_printer()` (lines 497–506) refuses to open a socket unless `is_local_lan_address()` returns `true` (when `strict_lan_only_` is enabled, which defaults to `true`).

### 3.1 How `is_local_lan_address()` Works Mathematically (Lines 268–292)

An IPv4 address like `192.168.1.42` is simply **four 8-bit unsigned integers packed into one 32-bit unsigned integer (`quint32`)**:
```text
Bit position:  31      24 23      16 15       8 7        0
              +----------+----------+----------+----------+
ipv4 (32-bit):|  octet a |  octet b |  octet c |  octet d |
              +----------+----------+----------+----------+
192.168.1.42: |   192    |   168    |    1     |    42    |
              |  0xC0    |  0xA8    |   0x01   |   0x2A   |
```
To extract the top two octets `a` and `b` in C, we right-shift by 24 and 16 bits and mask with `0xFF`:
```cpp
const quint8 a = static_cast<quint8>((ipv4 >> 24) & 0xFFu);
const quint8 b = static_cast<quint8>((ipv4 >> 16) & 0xFFu);
```
Now check the exact **CIDR prefix** ranges defined by **RFC 1918** (Private Internets), **RFC 1122** (Loopback), and **RFC 3927** (Link-Local):

| Address Range (CIDR) | Prefix Bits Fixed | Octet Check in `is_local_lan_address()` | Purpose |
|---|---|---|---|
| `10.0.0.0/8` | Top 8 bits = `10` | `a == 10` | RFC-1918 Class A private LAN |
| `172.16.0.0/12` | Top 12 bits = `10101100 0001` | `a == 172 && b >= 16 && b <= 31` | RFC-1918 Class B private LAN (`172.16.0.0` – `172.31.255.255`) |
| `192.168.0.0/16` | Top 16 bits = `192.168` | `a == 192 && b == 168` | RFC-1918 Class C home WiFi LAN |
| `127.0.0.0/8` | Top 8 bits = `127` | `a == 127` (plus `"localhost"`, `"::1"`) | Loopback (used by Virtual Simulator) |
| `169.254.0.0/16` | Top 16 bits = `169.254` | `a == 169 && b == 254` | Link-local / ad-hoc WiFi |
| `*.local`, `*.lan` | mDNS / local suffix | `endsWith(".local") \|\| endsWith(".lan")` | Local mDNS printer hostnames |

Notice why `172.16.0.0/12` checks `b >= 16 && b <= 31`:
- `12` prefix bits = `8` bits from octet `a` (`172`) + the top `4` bits of octet `b` (`0001xxxx` in binary).
- Binary `0001_0000` = decimal `16`; binary `0001_1111` = decimal `31`!
- Any arbitrary public hostname (e.g., `crealitycloud.com` or `8.8.8.8`) fails `addr.setAddress(trimmed)` or falls through all five `if` checks and returns `false` — **without even performing a DNS lookup**!

### 3.2 Two-Pronged Offline LAN Discovery (`discover_printers`, Lines 356–495)

When you click **Scan WiFi**, `HalotWifiClient` locates Halot printers on your router with two parallel mechanisms:
1. **UDP Local-Subnet Broadcast (lines 364–372):** Binds an ephemeral `QUdpSocket` and broadcasts `{"cmd":"CMD_DISCOVER","client":"SandyR6-HalotR6"}` to `255.255.255.255` on UDP ports `18189`, `2020`, and `55555`. Any printer replying with JSON (`model` / `machineName` / `port`) is verified through `is_local_lan_address()` and emitted via `printer_discovered()`.
2. **Active `/24` Subnet TCP Probe on Port `:18188` (lines 374–405, 444–495):**
   - Inspects every active non-loopback IPv4 network interface via `QNetworkInterface::allInterfaces()`.
   - Extracts each local `/24` prefix (e.g., `192.168.1.`) and queues `.1` through `.254`, plus `127.0.0.1` so a running Virtual Simulator is always discovered too.
   - `pump_lan_scan_batch()` runs every 40 ms and maintains up to **32 concurrent non-blocking `QTcpSocket` probes**, each armed with a **280 ms** timeout timer. Probing 254 addresses takes only ~2.5 seconds and never blocks the GUI thread!

---

## 4. The Creality Halot R6 `:18188` Protocol & Cryptography (`halot_wifi_client.cpp`)

### 4.1 DES-CBC Authentication (`"a85e9d68"` Key & `LowerKey`)

Every command sent to a password-protected Creality Halot R6 must include a `"token"` string derived from the 1–8 character **HALOT BOX Password** configured on the printer's touchscreen (`Settings → Print Settings → HALOT BOX → Password`).

Creality Halot Box firmware uses **FIPS 46-3 DES** (Data Encryption Standard, 1977) with a quirky fixed-key recipe. Let's trace every single byte of `compute_halot_des_token()` (`halot_wifi_client.cpp`, lines 224–266):

#### Step A: Plaintext Preparation & PKCS#7 Padding (Lines 233–241)
DES encrypts data in **8-byte (64-bit) blocks**.
- Convert the password to Latin-1 / ASCII bytes (`plain`).
- If `plain.size() < 8`, apply **PKCS#7 padding**: fill the remaining `pad = 8 - plain.size()` bytes with the byte value `pad` itself!
  - Example: Password `"1234"` (4 bytes) → `pad = 4` → `{'1', '2', '3', '4', 0x04, 0x04, 0x04, 0x04}`.
  - Example: Password `"123456"` (6 bytes) → `pad = 2` → `{'1', '2', '3', '4', '5', '6', 0x02, 0x02}`.
- If `plain.size() >= 8`, take the first 8 bytes. (Note: Creality Halot firmware rejects passwords longer than 8 characters with `TOKEN_ERROR`, so `CompanionWindow` displays a warning if `password_.size() > 8`.)

#### Step B: Why DES-CBC with Zero IV Equals DES-ECB on Block 0
In **CBC (Cipher Block Chaining)** mode, each 8-byte plaintext block $P_i$ is XORed with the previous ciphertext block $C_{i-1}$ before encryption, and block 0 is XORed with an **Initialization Vector (IV)**:
$$C_0 = \text{DES\_Encrypt}(P_0 \oplus \text{IV},\; K)$$
Because Creality sets $\text{IV} = \{0,0,0,0,0,0,0,0\}$ and $P_0 \oplus 0 = P_0$, encrypting the first 8-byte block is mathematically identical to a single **DES-ECB** block encryption with the fixed ASCII key `"a85e9d68"`:
```cpp
const uint8_t key_bytes[8] = {0x61, 0x38, 0x35, 0x65, 0x39, 0x64, 0x36, 0x38}; // "a85e9d68"
```

#### Step C: How `des_encrypt_block()` Works in Pure C Bitshifts (Lines 68–159)
Instead of linking OpenSSL (which deprecated DES in OpenSSL 3.0 and complicates cross-platform builds), SandyR6 implements FIPS 46-3 DES cleanly in ~90 lines of standard C++:
1. **`des_permute(in, tbl, in_bits, out_bits)` (lines 116–123):** DES tables use **1-based MSB-first** bit numbering (bit 1 is the leftmost bit, bit 64 is the rightmost bit). To read bit `tbl[i]` from an `in_bits`-wide integer, we shift right by `(in_bits - tbl[i])` and mask with `1ULL`, then shift it into `out`:
   ```cpp
   const uint64_t bit = (in >> (in_bits - tbl[i])) & 1ULL;
   out = (out << 1) | bit;
   ```
2. **Key Schedule (lines 126–136):** Permutes the 64-bit key through `kDesPC1` into 56 bits (dropping the 8 parity bits), splits into two 28-bit halves `C` and `D`, and for each of the 16 rounds rotates both left by `kDesShifts[r]` (1 or 2 bits) and compresses through `kDesPC2` to generate 16 48-bit round subkeys `subkeys[0..15]`.
3. **16-Round Feistel Network (lines 138–155):**
   - Applies Initial Permutation `kDesIP` and splits the 64-bit block into 32-bit `L` and `R`.
   - Each round expands `R` from 32 → 48 bits (`kDesE`), XORs with `subkeys[r]`, splits into eight 6-bit chunks `b6`, looks up each 6-bit chunk in its non-linear **S-box** `kDesS[i][row * 16 + col]` (where outer bits 5 and 0 pick `row 0..3` and inner bits 4..1 pick `col 0..15`) producing 4 bits × 8 = 32 bits, permutes via `kDesP`, and swaps `next_r = L ^ f; L = R; R = next_r;`.
4. **Final Permutation (lines 157–158):** Swaps halves `(R << 32) | L` and applies `kDesFP` (the exact inverse of `kDesIP`).
   - `halot_des_encrypt_block_u64()` is exposed in the header specifically so the unit test suite verifies the implementation against official **NIST FIPS 46-3 Known-Answer Test (KAT)** vectors!

#### Step D: The Creality `LowerKey` Quirk & Base64 Encoding (Lines 252–265)
Here is the detail that trips up almost every third-party Halot client unless reverse-engineered carefully:
- Take the 8 encrypted bytes `enc` in Big-Endian order.
- **If `plain.size() > 4` (i.e., a 5-to-8 character password)**, append a fixed 8-byte constant called `kLowerKey` (`{0xAC, 0x47, 0xB0, 0x02, 0x88, 0x15, 0x6E, 0x5C}`), making **16 bytes total**!
- If `plain.size() <= 4`, keep only the first **8 bytes**.
- Finally, **Base64-encode** those 8 or 16 bytes into the JSON `"token"` string!

### 4.2 Connection Handshake, Polling & Bidirectional Telemetry

Let's follow the exact timeline once `HalotWebSocket` emits `connected()` (`on_ws_connected()`, lines 533–570):

1. **Staggered Handshake (lines 549–555):**
   - Immediately sends `{"cmd":"VERSION_CHECK"}`.
   - Waits **180 ms** via `QTimer::singleShot(180, ...)` before sending the first `GET_PRINT_STATUS`.
   - **Why the 180 ms stagger?** Cheap embedded WiFi stacks inside resin printers sometimes coalesce two back-to-back JSON frames into one receive buffer and drop the second one. Spacing them by 180 ms guarantees reliable firmware parsing.
2. **Periodic Polling (lines 300–301, 608–667):**
   - `poll_timer_` fires every `telemetry_interval_ms_` (default **2,500 ms**, configurable from 0.5 s to 5.0 s in the UI, clamped to `250..15000 ms`).
   - Skips polling while `uploading_ == true` so telemetry frames never collide with binary upload frames.
   - Checks **link staleness** (line 613): if no RX packet has arrived for `> max(4500 ms, interval * 3)`, flags `status_.link_stale = true` so the UI badge turns red (`STALE`).
   - In `Auto` or `HalotBoxNative` dialect (lines 660–666), sends strictly clean native Creality JSON (no unsolicited RFC 6455 Ping frames that confuse older Halot firmwares):
     ```json
     {"cmd":"GET_PRINT_STATUS","token":"<DES-Base64-token>"}
     ```
   - In `ExtendedSync` dialect (lines 642–657), also sends an RFC 6455 Ping containing the millisecond epoch timestamp plus `CMD_TELEMETRY_SYNC`.
3. **Resilient Embedded-Firmware JSON Parsing (`handle_incoming_json_payload`, lines 865–935):**
   Real Creality Halot firmwares exhibit three notorious quirks that break naive JSON parsers — and `HalotWifiClient` explicitly handles all three:
   - **Binary-framed JSON (line 865):** Some firmware versions send UTF-8 JSON inside WebSocket Binary frames (`opcode 0x02`) instead of Text frames (`0x01`). Both `on_ws_text` and `on_ws_binary` route into `handle_incoming_json_payload()`.
   - **Trailing NUL (`'\0'`) bytes (lines 884–886):** C-string firmware buffers often include trailing `\0` padding, which causes `QJsonDocument::fromJson()` to fail with a parse error. `clean.replace('\0', "")` strips them first.
   - **Concatenated JSON objects (`{...}{...}`, lines 900–928):** If the printer flushes two replies in one frame, a lightweight brace-depth scanner (respecting `"..."` strings and `\"` escapes) splits and feeds each top-level `{...}` object independently to `parse_telemetry_json()`.
4. **Type-Safe Flexible Field Extraction (`parse_telemetry_json`, lines 937–1342):**
   Different Halot models (Halot One, Halot R6, Halot Mage) send numbers either as JSON numbers (`42`) or as quoted strings (`"42"`), and wrap fields either at the root or inside `"data"`, `"result"`, `"info"`, `"params"`, or `"status"`.
   - `find_val({...}, v)` searches the root object and all 5 nested containers across multiple key aliases (e.g., `{"curSliceLayer", "curLayer", "currentLayer", "layer"}`).
   - `json_as_double`, `json_as_int`, and `json_as_bool` safely parse both native JSON primitives and quoted strings.
   - `normalize_halot_state` maps firmware strings (`PRINT_IDLE`, `PRINT_GENERAL`, `PRINT_PROCESSING`, `PRINT_PAUSE`, `PRINT_COMPLETE`, `TOKEN_ERROR`) and numeric enums (`0..5`) into clean canonical states (`Idle`, `Printing`, `Paused`, `Finished`, `TOKEN_ERROR`).
   - **Command ACK guard (`is_cmd_ack`, lines 1141–1159):** Native Halot control ACKs look like `{"cmd":"PRINT_PARA_SET","status":"OK"}`. Without `is_cmd_ack`, the generic `"status"` extractor would overwrite the printer's state `"Printing"` with `"OK"`! Instead, control ACKs trigger a clean `request_status()` refresh 250 ms later.

### 4.3 Live Parameter Tuning Without Re-Slicing (`PRINT_PARA_SET`, Lines 669–707)

One of the Halot R6's best features is **live exposure and lift adjustment mid-print** without touching the file on flash. When you click **Push Live to Printer**, `push_live_print_params()` sends the exact native Creality Halot Box command:
```json
{
  "cmd": "PRINT_PARA_SET",
  "bottomExposureNum": "4",
  "delayLight": "2",
  "eleSpeed": "2",
  "initExposure": "25",
  "printExposure": "2.20",
  "printHeight": "8",
  "token": "<DES-Base64-token>"
}
```
Pay attention to two subtle unit/type details enforced in lines 673–689:
- **Every numeric parameter is serialized as a JSON string** (`QString::number(...)`), matching Creality's firmware expectations.
- **`eleSpeed` is in mm/s (`1..10`)**, whereas `.cxdlpv4` files and the UI display lift speed in **mm/min**. Therefore `push_live_print_params` divides by 60 (`std::clamp(llround(lift_speed_mm_m / 60.0), 1, 10)`), and `parse_telemetry_json` multiplies `eleSpeed <= 15.0` back by `60.0` when reading telemetry from the printer!

### 4.4 Chunked Compressed File Upload (`START_FILE` → `START_DATA` → `CHECK_DATA`)

Uploading a multi-megabyte `.cxdlpv4` file over 2.4 GHz WiFi to a Halot R6 happens in a four-stage state machine (`upload_cxdlpv4_file`, lines 1344–1529, plus ACK handlers at lines 969–1119):

```text
  Host (SandyR6 Companion)                             Creality Halot R6 (:18188)
  ────────────────────────                             ──────────────────────────
  1. Compute MD5 (32-char lowercase hex) of file
     TX Text: {"cmd":"START_FILE", "filename":"...",
               "key":"<md5>", "offset":"0",
               "size":"<bytes>", "compress":false,
               "token":"<des>"}  ────────────────────► Printer checks free storage & USB
                                                       RX Text: {"cmd":"START_FILE",
                                 ◄────────────────────  "compress":true/false,
                                                        "offset":"0", "errorcode":0}

  2. Codec Probe (Chunk #0 = 64 KB raw)
     Build codec queue based on printer's "compress" flag:
       if compress==true:  [QtQCompress, RawZlib, Gzip, RawUncompressed]
       if compress==false: [RawUncompressed, QtQCompress, RawZlib, Gzip]
     TX Binary: encoded chunk #0 ────────────────────► Printer tries to decompress & write
                                                       RX Text: {"cmd":"START_DATA",
                                 ◄────────────────────  "received":"65536", "size":"..."}
     • If received > upload_offset_: LOCK CODEC! Advance offset = received.
     • If received == 0 and not locked: try NEXT codec in queue automatically!

  3. ACK-Paced Streaming (Chunks #1..N = 128 KB raw each)
     TX Binary: encoded chunk #k ────────────────────► Printer decompresses & writes
                                 ◄──────────────────── RX Text: {"cmd":"START_DATA",
                                                        "received":"<cumulative>"}
     (Repeats until upload_offset_ == total file size)

  4. Final Integrity Verification (20 s verify timer)
                                 ◄──────────────────── Printer hashes file & compares MD5
                                                       RX Text: {"cmd":"CHECK_DATA",
                                                        "key":"<md5>", "checkstate":1}
     • checkstate == 1 -> SUCCESS! (0 = verification failed)
     • If "Send & Start Print" was clicked: waits 250 ms, sends START_PRINT!
```

**Why does `QtQCompress` look different from raw zlib or Gzip?**
All three use the exact same **RFC 1951 DEFLATE** compression algorithm underneath, just with different thin wrappers:

| Codec | Wire Format | How SandyR6 Builds It (`halot_wifi_client.cpp`) |
|---|---|---|
| **Qt `qCompress`** | `[4B Big-Endian uncompressed length] [2B zlib header (0x78 ...)] [DEFLATE] [4B Adler-32]` | `qCompress(raw_chunk, 1)` (level 1 = fast on Sandy Bridge & Cortex-A78!) |
| **Raw zlib (RFC 1950)** | `[2B zlib header] [DEFLATE] [4B Adler-32]` | `qCompress(raw_chunk, 1).mid(4)` (strips the 4-byte Qt length prefix) |
| **Gzip (RFC 1952)** | `[10B Gzip header 0x1F 0x8B 0x08 ...] [DEFLATE] [4B LE IEEE CRC-32] [4B LE ISIZE]` | `gzip_compress_bytes()` (lines 39–55): strips 6 bytes (`4B len + 2B zlib`) from front and `4B Adler-32` from back of `qCompress`, wraps with Gzip header + IEEE CRC-32 trailer! |
| **Raw Uncompressed** | `[raw bytes]` | Sent verbatim |

Because Creality Halot Box desktop software was itself built with Qt, real Halot R6 firmwares reporting `"compress": true` typically expect **Qt `qCompress`** framing! Having the automatic 4-codec probe on chunk #0 means SandyR6 Companion adapts cleanly across firmware updates without requiring manual user guesswork.

*(There is also an alternate `UploadTransport::HttpMultipart` path in lines 1575–1644 that opens a separate TCP connection and sends a standard `POST /upload HTTP/1.1` `multipart/form-data` request for firmwares/simulators exposing an HTTP upload endpoint.)*

### 4.5 The Built-in `127.0.0.1` Virtual Halot R6 Simulator (`HalotR6SimulatorServer`, Lines 1671–2315)

How do you test WebSocket framing, DES passwords, live parameter pushes, pause/resume, vat cleaning, and compressed file uploads **without owning a Halot R6 or risking a real resin print**?

Click **Virtual Sim** in the top bar! `HalotR6SimulatorServer` is a full RFC 6455 WebSocket + HTTP server built directly into the companion executable:
- **Strictly Loopback-Only (line 1713):** `server_->listen(QHostAddress::LocalHost, port)` binds strictly to `127.0.0.1` — it is never reachable from other machines on your network.
- **Dual-Protocol Demuxing (lines 1758–1791):** Peeks at the first HTTP header line. If it starts with `POST /upload`, it handles HTTP multipart uploads and replies `HTTP/1.1 200 OK`; otherwise it computes the RFC 6455 `Sec-WebSocket-Accept` SHA-1 hash and upgrades the connection to a live WebSocket!
- **Real DES Token Validation (lines 1983–1999):** If you type a password before starting the simulator, it computes `compute_halot_des_token(required_password_)` and rejects mismatched tokens with `{"printStatus":"TOKEN_ERROR"}` — identical to real Halot R6 hardware!
- **1 Hz Physics & Thermal Simulation (`on_sim_tick`, lines 2269–2315):** Every second, it simulates WiFi RSSI jitter (`-47 ± 1 dBm`), advances `current_layer` during `"Printing"`, updates `elapsed_s`, `remaining_s`, `z_pos_mm`, LED temperature warming up toward 43.5 °C (and cooling back toward 28.4 °C when idle), fan RPM ramping from 1850 to 3100+, and broadcasts live status packets to all connected clients.
- **All 4 Upload Compression Modes (`SimCompressMode`, lines 297–302 & 2202–2267):** In `sandyr6_companion_tests`, the simulator is instantiated in `None`, `QtQCompress`, `RawZlib`, and `Gzip` modes to prove the client's 4-codec auto-negotiation works byte-for-byte!

---

## 5. Offline `.cxdlpv4` Document Reader, RLE Peak-Peel Scanner & Patcher (`cxdlpv4_document.{hpp,cpp}`)

Before a `.cxdlpv4` file ever touches WiFi, `Cxdlpv4Document` parses and validates the entire binary container in memory.

### 5.1 Safe Endianness Helpers & Avoiding C Strict-Aliasing UB (Lines 13–53)

A `.cxdlpv4` file mixes **Big-Endian** fields (prefix string lengths, format version, and the trailing 4-byte CRC-32 footer) with **Little-Endian** fields (main header, print parameters, layer table, and IEEE-754 `float`s).

Notice how `rd_f32_le()` and `wr_f32_le()` convert between raw bytes and `float`:
```cpp
float rd_f32_le(const uint8_t* p) {
    uint32_t u = rd_u32_le(p);
    float f = 0.0f;
    std::memcpy(&f, &u, sizeof(float));
    return f;
}
```
> **C Pitfall Explained:** Many C beginners write `return *(float*)p;`. That has **two bugs**: (1) if `p` isn't 4-byte aligned, some CPUs fault or slow down; (2) casting `uint8_t*` to `float*` violates C/C++ **strict aliasing** rules (Undefined Behavior under `-O3`!). Using `std::memcpy` into a local `float` is 100% legal standard C and C++, and GCC/Clang optimizes it down to a single register move (`vmovd` / `fmov`) with zero function-call overhead!

### 5.2 Container Layout & Lazy Layer Indexing (`load_from_file`, Lines 70–215)

When loading a `.cxdlpv4` file:
1. **RAM Budget Check (line 83):** Verifies `file_size + 16 MiB` fits inside `MemoryBudget` before allocating `raw_`.
2. **Footer Checksum Verification (lines 98–100):** Reads the last 4 bytes as Big-Endian `stored_crc32` and computes `sandyr6::cxdlpv4_crc32_ieee0(raw_.data(), raw_.size() - 4)`.
3. **Header & Offsets (lines 103–138):** Reads the length-prefixed magic string (`"CXSW3DV2"`), 16-bit BE version (`4`), machine name (`"HALOT-R6"`), and records four critical byte offsets inside `raw_`: `main_hdr_off_`, `print_params_off_`, `slicer_cfg_off_`, and `layer_table_off_`.
4. **Thumbnails (lines 140–160):** Decodes both the large (e.g., 300×300) and small RGB565 touchscreen previews via `decode_cxdlp_preview_rle()`.
5. **Lazy Layer Table (lines 180–208):** Instead of decompressing 1,500 layers × 4.15 MB = **6.2 GB of RAM** upfront, it reads only the compact 40-byte Layer Definition entries and the 44-byte per-layer motion header at each `data_offset`. Each individual layer is RLE-decoded on demand in `decode_layer()` (lines 217–250) when you scrub the slider or track a live print!

### 5.3 Zero-Framebuffer Peak FEP Peel Scanner (`scan_peak_peel_area`, Lines 252–308)

Why do resin prints fail mid-way? Usually because a single layer has a massive flat cross-section (or an unvented suction cup) that glues the print to the FEP vat film.

`scan_peak_peel_area()` finds the single worst-case peel layer across the entire `.cxdlpv4` file **without allocating a single 4 MB image buffer**. Because Creality's 7-bit grayscale RLE encodes runs as `(color_7bit, run_length)`:
```cpp
if (color > 0) weighted += static_cast<uint64_t>(color) * run;
```
- Each pixel has a grayscale intensity `color` in `0..127` (supporting anti-aliased edges).
- Multiplying `color * run` directly in the compressed RLE stream computes the exact anti-aliased cured area in microseconds:
  $$\text{Area (mm}^2\text{)} = \frac{\text{weighted}}{127.0} \times \text{px\_w} \times \text{px\_h}$$
- Summing $\text{Area} \times \text{layer\_height\_mm} / 1000.0$ across all layers yields the exact **voxel resin volume in mL**!

### 5.4 In-Place Parameter Patching (`save_patched`, Lines 310–382)

Want to bump normal exposure from 2.0 s to 2.3 s or slow lift speed from 120 to 80 mm/min without reopening the 3D STL and re-slicing 2,000 layers?
`save_patched()` clones `raw_` into `out` and patches **all four locations** that Halot R6 firmware reads:
1. **Print Parameters block** (`print_params_off_ + 0..48`): lift heights, lift/retract speeds, light-off delays, normal & bottom exposures.
2. **Slicer Extra Config mirror** (`slicer_cfg_off_ + 56, +60`): mirrored bottom & normal exposure floats.
3. **Every Layer Definition entry + 44-byte per-layer motion header** (lines 341–361): distinguishes `i < bottom_layer_count` from normal layers, updates exposure, light-off, lift height, lift speed, and retract speed for every layer, and recalculates `total_time_s` (`main_hdr_off_ + 44`).
4. **Fresh Big-Endian CRC-32/IEEE0 footer** (lines 368–369): recomputes `cxdlpv4_crc32_ieee0(out.data(), out.size() - 4)` and writes it to the last 4 bytes so the printer accepts the patched file as 100% authentic.

---

## 6. Deep Dive Box: IEEE 802.3 CRC-32 (`__crc32d`) vs. Castagnoli CRC-32C (`__crc32cd`)

> ### Educational Box: The Real Android Hardware CRC-32 Bug (and How Runtime Self-Verification Prevents It Forever!)
>
> **File:** `sandyr6-companion-android/app/src/main/cpp/halot_neon_core.cpp` (lines 220–293, 462–471)
>
> #### 1. What Is a CRC-32 Polynomial? (From C Bitshifts)
> A **Cyclic Redundancy Check (CRC-32)** treats an entire file as one gigantic binary number and computes its remainder when divided by a fixed 33-bit **generator polynomial** using carry-less arithmetic (XOR instead of subtraction).
>
> In pure C, a 1-bit-at-a-time CRC loop looks like this (`halot_wifi_client.cpp`, lines 27–36):
> ```c
> uint32_t crc = init;
> for (size_t i = 0; i < len; ++i) {
>     crc ^= data[i];
>     for (int b = 0; b < 8; ++b) {
>         // If LSB is 1, shift right and XOR with the reflected 32-bit polynomial:
>         crc = (crc & 1u) ? ((crc >> 1) ^ POLYNOMIAL) : (crc >> 1);
>     }
> }
> return crc ^ xorout;
> ```
> There are **two completely different** popular CRC-32 polynomials in the industry:
>
> | Standard | Reversed Polynomial | Used By | ARMv8 ACLE Hardware Intrinsics (`<arm_acle.h>`) |
> |---|---|---|---|
> | **IEEE 802.3 (CRC-32)** | **`0xEDB88320`** | Ethernet, ZIP, PNG, **Gzip (RFC 1952)**, **Creality `.cxdlpv4`** | **`__crc32b`**, `__crc32h`, `__crc32w`, **`__crc32d`** |
> | **Castagnoli (CRC-32C)** | **`0x82F63B78`** | iSCSI, ext4, Btrfs, LevelDB, Intel SSE4.2 `crc32` | **`__crc32cb`**, `__crc32ch`, `__crc32cw`, **`__crc32cd`** |
>
> And within IEEE 802.3 (`0xEDB88320`), there are **two initialization variants** used in SandyR6:
> - **Standard IEEE 802.3 (`crc32_ieee_std_hw`):** `init = 0xFFFFFFFF`, `xorout = 0xFFFFFFFF`. For the 9-byte ASCII test string `"123456789"`, this MUST produce **`0xCBF43926`**. Used by RFC 1952 Gzip upload chunks.
> - **Creality `.cxdlpv4` IEEE0 (`crc32_ieee0_hw`):** `init = 0x00000000`, `xorout = 0x00000000` (same `0xEDB88320` polynomial, zero initial/final XOR!). Stored Big-Endian in the last 4 bytes of every `.cxdlpv4` file.
>
> #### 2. Why the Real Android Bug Happened!
> Look closely at the ARMv8 intrinsic names in `<arm_acle.h>`:
> - `__crc32d(crc, u64)` → `CRC32X` instruction → **IEEE 802.3** (`0xEDB88320`)
> - `__crc32cd(crc, u64)` → `CRC32CX` instruction → **Castagnoli CRC-32C** (`0x82F63B78`)
>
> That single extra letter **`c`** stands for **Castagnoli** — NOT "CRC"! It is one of the most famous traps in ARM64 systems programming (compounded by x86 SSE4.2 `_mm_crc32_u64` only implementing Castagnoli!). If an Android build accidentally calls `__crc32cd` / `__crc32cb`:
> 1. Every valid `.cxdlpv4` file sliced on the Linux desktop shows **`CRC32 MISMATCH`** on Android!
> 2. Any `.cxdlpv4` file patched on Android gets a Castagnoli footer that the **Creality Halot R6 printer rejects as corrupted**!
> 3. Gzip chunks compressed on Android get a Castagnoli trailer that fails standard `gunzip` verification!
>
> #### 3. The Fix & Bulletproof Runtime Self-Verification (`halot_neon_core.cpp`, Lines 240–283)
> First, `crc32_hw_ieee()` uses strictly the IEEE 802.3 instructions `__crc32d` (8 bytes per instruction!) and `__crc32b` (1-byte tail), using `std::memcpy(&v, data + i, 8)` so unaligned buffers are 100% safe:
> ```cpp
> for (; i + 8 <= len; i += 8) {
>     uint64_t v = 0;
>     std::memcpy(&v, data + i, 8);
>     crc = __crc32d(crc, v); // ARMv8 CRC32X -> IEEE 802.3 (0xEDB88320)
> }
> for (; i < len; ++i) {
>     crc = __crc32b(crc, data[i]); // ARMv8 CRC32B -> IEEE 802.3 (0xEDB88320)
> }
> ```
> Second — and even better — **`hw_crc32_verified_ok()` (lines 257–273)** runs a **one-time self-test lambda** on first call (thread-safely initialized once via C++ `static const bool ok = [](){ ... }();`) that validates four independent paths against the exact software IEEE 802.3 lookup table (`crc32_sw_ieee`):
> 1. `std_ok`: Standard IEEE 802.3 check vector `"123456789"` == `0xCBF43926u`.
> 2. `i0_ok`: IEEE0 (`init=0`) on `"123456789"` matches `crc32_sw_ieee`.
> 3. `bulk_ok`: 45-byte synthetic buffer exercises multiple 8-byte `__crc32d` iterations + 5-byte `__crc32b` tail.
> 4. `unal_ok`: Unaligned pointer `kBuf + 3` (42 bytes) verifies unaligned `memcpy` loading.
>
> If *any* of the 4 checks ever failed (e.g., on a buggy SoC or accidental future refactor), `crc32_core()` silently falls back to `crc32_sw_ieee()`! And as a final belt-and-suspenders safeguard, `Cxdlpv4AndroidDoc::load_from_memory()` (lines 464–470) cross-checks any mismatch against `crc32_sw_ieee()` before ever flagging a file invalid.

---

## 7. Desktop Companion UI, Elapsed Timer State Machine & Live Preview (`companion_window.{hpp,cpp}`)

### 7.1 Rolling Telemetry Sparkline (`TelemetryGraphWidget`, Lines 71–159)

`TelemetryGraphWidget` subclasses `QWidget` and overrides `paintEvent()` to draw a smooth 60-sample rolling sparkline using pure `QPainter` (no external charting libraries needed):
- **Adaptive Legend (lines 98–117):** Real Creality Halot R6 firmware does not always emit `ledTemp` or `zPos` over `:18188`, whereas the Virtual Simulator does. The widget scans `samples_` for `has_led_temp` and `has_z_pos` and automatically switches its cyan curve between **Z-Pos (mm)** and **Progress (%)**, and only draws the amber **LED Temp (C)** curve when the printer reports temperature!
- **Coordinate Normalization (lines 128–141):** Maps sample index `i` across `plot.left() .. plot.right()` and clamps value `v` into `[min_v, max_v]`, inverting Y (`plot.bottom() - ny * plot.height()`) because screen coordinates grow downward.

### 7.2 The Remaining-Time-Referenced `PRINTING` Elapsed Timer State Machine (Lines 1409–1565)

Why does tracking **Elapsed Print Time** need a dedicated 150-line state machine (`update_elapsed_timer_from_status` and `current_elapsed_seconds`)?

Because real Creality Halot R6 `:18188` firmware has three tricky behaviors:
1. It reliably reports **`remaining_s`** (`printRemainTime`), counting down as layers complete — but often reports `elapsed_s == 0`!
2. If you connect to the printer **halfway through a 3-hour print**, a naive local stopwatch would start at `00:00:00` instead of `01:30:00`.
3. If you **pause** the print (or if WiFi drops briefly), a naive wall-clock timer keeps ticking during pause, or jumps wildly if you adjust exposure mid-print via `PRINT_PARA_SET` (which makes `remaining_s` suddenly *increase*!).

SandyR6 Companion v0.6rc solves all three with a **Remaining-Time-Referenced State Machine** driven by seven state variables (`companion_window.hpp`, lines 157–165):
- `elapsed_accum_ms_` — banked elapsed milliseconds committed from previous ticks/segments
- `elapsed_seg_clock_` (`QElapsedTimer`) — monotonic sub-second stopwatch running *between* printer remaining-time decrements
- `elapsed_running_` — `true` only while actively printing
- `elapsed_total_ref_s_` — estimated total print duration anchor (`elapsed + remaining`)
- `last_printing_remain_s_` / `has_printing_remain_ref_` — last observed `remaining_s` during `PRINTING`
- `elapsed_job_key_` — `printer_base.toLower() + "#" + total_layers` (detects when a brand-new job starts!)
- `elapsed_state_tag_` — HUD status label (`IDLE`, `PRINTING (REF REM)`, `PRINTING`, `PAUSED`, `DONE`, `OFFLINE`, `STOPPED`)

Let's trace every state transition in `update_elapsed_timer_from_status()`:

```text
                       ┌──────────────────┐
         (active_file  │       IDLE       │◄────────────────────┐
          empty)       │ (resets all = 0) │                     │
                       └────────┬─────────┘                     │
                                │ st.state == "Printing"        │ st.state == "Idle"
                                │ (is_new_job == true)          │
                                ▼                               │
                  ┌───────────────────────────┐                 │
                  │    PRINTING (REF REM)     │─────────────────┤
                  │  • Anchor total_ref_s     │                 │
                  │  • Bank delta_rem on drop │                 │
                  │  • Clamp smooth tick ≤65s │                 │
                  └─────┬───────────────┬─────┘                 │
                        │               │                       │
      Paused / Offline  │               │ Finished / Completed  │
      (freeze accum_ms) │               │ (snap >= total_ref_s) │
                        ▼               ▼                       │
              ┌──────────────┐   ┌──────────────┐               │
              │PAUSED/OFFLINE│   │     DONE     │───────────────┘
              └──────┬───────┘   └──────────────┘
                     │ Resume ("Printing", was_paused_or_offline)
                     │ Re-anchor total_ref = cur_el_s + remaining_s
                     └──────────────► back to PRINTING (REF REM)
```

Walk through the four subtle mathematical cases inside `st.state == "Printing"`:
1. **New Job Initialization (`is_new_job`, lines 1442–1469):**
   - Best anchor: if the matching `.cxdlpv4` file is loaded locally (`matched_doc`) and its header `doc_total_s > st.remaining_s`, set `elapsed_total_ref_s_ = doc_total_s`.
   - Mid-print attach without local file (lines 1451–1456): if `current_layer > 1`, estimate total time from progress fraction `frac = clamp(cur / total, 0.0, 0.98)`:
     $$\text{elapsed\_total\_ref\_s} = \text{round}\!\left(\frac{\text{remaining\_s}}{\max(0.02,\; 1 - \text{frac})}\right)$$
   - Initial banked elapsed time = `max(elapsed_total_ref_s - remaining_s, st.elapsed_s)`.
2. **Smooth 1-Second Ticking With Anti-Runaway Clamp (`current_elapsed_seconds`, lines 1409–1416):**
   ```cpp
   const qint64 seg_ms = elapsed_seg_clock_.elapsed();
   total_ms += has_printing_remain_ref_ ? std::min<qint64>(seg_ms, 65000) : seg_ms;
   ```
   Between printer `remaining_s` updates (which often step down once per layer or once per minute), the HUD ticks smoothly every second via `elapsed_tick_timer_` (1,000 ms). Capping `seg_ms` at **65,000 ms** ensures that if the printer stalls or pauses silently without updating `remaining_s`, the displayed elapsed time never runs away!
3. **Remaining Time Decrements (`st.remaining_s < last_printing_remain_s_`, lines 1493–1500):**
   Computes both `by_delta_ms = elapsed_accum_ms_ + (last - cur) * 1000` and `by_total_ms = (total_ref - cur) * 1000`, commits `max(by_delta_ms, by_total_ms)`, updates `last_printing_remain_s_`, and restarts `elapsed_seg_clock_` from 0.
4. **Remaining Time Increases Mid-Print (`st.remaining_s > last_printing_remain_s_`, lines 1501–1506):**
   Happens when the user increases exposure or lift height via `PRINT_PARA_SET`! Instead of letting elapsed time jump backward, it freezes `elapsed_accum_ms_` at `cur_el_s` and smoothly re-anchors `elapsed_total_ref_s_ = cur_el_s + st.remaining_s`.

### 7.3 Enlarged Live 3D Model Miniature & Active UV Layer Slice (`refresh_live_print_preview`, Lines 1567–1671)

The Creality Halot R6 `:18188` protocol reports the active filename and `curSliceLayer`, **but never streams thumbnails or layer bitmaps back from printer flash**. To give you real-time visual monitoring anyway, `CompanionWindow` displays two enlarged **196×196 px** preview slots side-by-side:
- **Left slot (`live_thumb_label_`):** Displays the decoded 300×300 RGB565 3D model miniature from the locally loaded `.cxdlpv4` file.
  - How RGB565 → RGB888 bit-expansion works (`rgb565_to_qimage`, lines 44–59): a 16-bit RGB565 pixel packs `RRRRR_GGGGGG_BBBBB` (5 red, 6 green, 5 blue bits). Shifting and scaling maps 5-bit `0..31` and 6-bit `0..63` linearly onto `0..255`:
    ```cpp
    R = ((c >> 11) & 0x1Fu) * 255u / 31u;
    G = ((c >>  5) & 0x3Fu) * 255u / 63u;
    B = ( c        & 0x1Fu) * 255u / 31u;
    ```
- **Right slot (`live_slice_label_`):** When the printer's active filename matches the locally open `.cxdlpv4` (`printer_base.compare(doc_base, Qt::CaseInsensitive) == 0`), it maps 1-based `st.current_layer` to 0-based `target_idx = clamp(cur - 1, 0, n_layers - 1)`.
  - Uses change-detection (`last_live_preview_file_` and `last_live_preview_layer_`) so the layer RLE is only decoded when the printer actually moves to a new layer!
  - Downsamples the 1620×2560 monochrome mask by `step = max(1, max(w, h) / 320)`, flips Y (`sy = (dh - 1 - y) * step`) so screen up matches build-plate +Y, and renders uncured pixels as dark slate `(8, 10, 16)` and UV-cured pixels with a cool 405 nm cyan-blue tint `(lum*72%, lum*90%, lum*100%)`.
  - If a different file is printing, it displays a prominent **"Open Matching .cxdlpv4..."** button (`btn_load_matching_`).

---

## 8. How to Modify or Extend This Yourself (Practical Cookbook)

### Recipe 1: Add a New Halot R6 JSON Control Command (e.g., Toggle Printer Air Purifier / Camera)
1. **Declare the method** in `sandyr6-companion/src/halot_wifi_client.hpp` inside `HalotWifiClient`:
   ```cpp
   void set_camera_enabled(bool enabled);
   ```
2. **Implement it** in `sandyr6-companion/src/halot_wifi_client.cpp` using `current_auth_token()` and `send_cmd_json()`:
   ```cpp
   void HalotWifiClient::set_camera_enabled(bool enabled) {
       QJsonObject o;
       o["cmd"] = "CAMERA_CTRL"; // Check real firmware name in WiFi JSON Log tab!
       o["camera"] = enabled ? "1" : "0";
       o["token"] = current_auth_token();
       send_cmd_json(o);
   }
   ```
3. **Add a simulator handler** in `HalotR6SimulatorServer::handle_ws_text()` (around line 2138) so you can test it offline on `127.0.0.1` before trying it on real hardware.
4. **Wire a button** in `CompanionWindow::setup_ui()` (`companion_window.cpp`) and enable/disable it inside `update_control_enabled_states(bool connected)`.

### Recipe 2: Change Discovery Timeout or Add Custom UDP Broadcast Ports
- In `sandyr6-companion/src/halot_wifi_client.cpp`:
  - Line 369: add ports to `{quint16(18189), quint16(2020), quint16(55555)}`.
  - Line 447: change `active_probes_ < 32` to increase/decrease parallel TCP scan concurrency.
  - Line 486: change `timer->start(280)` to `500` ms if your WiFi router has high latency and misses printers during LAN scan.

### Recipe 3: Plot a New Curve on `TelemetryGraphWidget` (e.g., Vat Temperature)
1. `TelemetrySample` (`halot_wifi_client.hpp`, line 97) already stores `vat_temp_c`!
2. In `TelemetryGraphWidget::paintEvent()` (`companion_window.cpp`, lines 150–158), add one line:
   ```cpp
   if (any_temp) {
       draw_series([](const TelemetrySample& s) { return s.vat_temp_c; }, 15.0, 45.0, QColor(186, 139, 255));
   }
   ```
   and add a matching legend label at line 117.

### Recipe 4: Patch an Additional `.cxdlpv4` Header Field (e.g., Layer UV PWM)
1. Inspect the offset inside each 44-byte per-layer header in `Cxdlpv4Document::load_from_file()` (`cxdlpv4_document.cpp`, line 207 — `light_pwm` is at `lh + 40`).
2. Add `float light_pwm = 255.0f;` to `CxdlpPatchParams` in `cxdlpv4_document.hpp`.
3. In `Cxdlpv4Document::save_patched()` (around line 357), write `wr_f32_le(out, doff + 40, np.light_pwm);`. The trailing `cxdlpv4_crc32_ieee0` recomputation at line 368 automatically updates the checksum for you!

### Recipe 5: Build and Run the Offline Loopback Test Suite (Zero Hardware Required!)
```bash
cmake -B build-companion -S dev-branch/sandyr6-companion -DCMAKE_BUILD_TYPE=Release
cmake --build build-companion -j$(nproc)
ctest --test-dir build-companion --output-on-failure
```
This runs the NIST FIPS 46-3 DES Known-Answer Tests, Creality `"a85e9d68"` + `LowerKey` token tests, RFC-1918 LAN-guard unit tests, `.cxdlpv4` patching + CRC-32 tests, and live `127.0.0.1` WebSocket + compressed upload loopback tests!
