# SandyR6 Local AI Coding Guide — Dual-Model `llama-server` Setup (2B @ 8k + 3B @ 16k)

> **Branch**: `dual-8k-16k-dev` (replaces the retired `under-32k-dev` single-4B 32k approach)
> **Target Workstation**: Intel Core i5-2520M **Sandy Bridge** (2 physical cores / 4 threads, **AVX 1.0 only — NO AVX2, NO FMA, NO F16C**), **10 GB DDR3 RAM**, Arch Linux / Wayfire, 100% offline local loopback (`127.0.0.1`).

This guide explains **why** SandyR6 moved from a single 4B / 32k context setup to a **two-lane 2B @ 8k + 3B @ 16k architecture**, how the entire 465-file codebase and 2-tier AI map are engineered around those exact token ceilings, and **step-by-step instructions** to compile, configure, tune, and pair `llama-server` with Aider (or any OpenAI-compatible coding client) on legacy Sandy Bridge hardware.

---

## Table of Contents
1. [Why We Dropped 32k for Dual 2B @ 8k + 3B @ 16k](#1-why-we-dropped-32k-for-dual-2b--8k--3b--16k)
2. [How the `dual-8k-16k-dev` Codebase & 2-Tier Maps Fit 8k and 16k](#2-how-the-dual-8k-16k-dev-codebase--2-tier-maps-fit-8k-and-16k)
3. [Step 1 — Building `llama-server` Strictly for Sandy Bridge AVX 1.0](#3-step-1--building-llama-server-strictly-for-sandy-bridge-avx-10)
4. [Step 2 — Choosing GGUF Models & Quantizations for Both Lanes](#4-step-2--choosing-gguf-models--quantizations-for-both-lanes)
5. [Step 3 — 10 GB DDR3 RAM Budgeting (Simultaneous vs. Single-Slot)](#5-step-3--10-gb-ddr3-ram-budgeting-simultaneous-vs-single-slot)
6. [Step 4 — Deep-Dive Into Every `llama-server` Flag](#6-step-4--deep-dive-into-every-llama-server-flag)
7. [Step 5 — Ready-to-Run Launch Scripts (`:8080` & `:8081`)](#7-step-5--ready-to-run-launch-scripts-8080--8081)
8. [Step 6 — Connecting Aider (Fast Lane, Complex Lane & Architect/Editor Hybrid)](#8-step-6--connecting-aider-fast-lane-complex-lane--architecteditor-hybrid)
9. [Step 7 — Post-Edit Verification & Splitting New Code](#9-step-7--post-edit-verification--splitting-new-code)
10. [Step 8 — Troubleshooting on Legacy Sandy Bridge Hardware](#10-step-8--troubleshooting-on-legacy-sandy-bridge-hardware)

---

## 1. Why We Dropped 32k for Dual 2B @ 8k + 3B @ 16k

Running a 4B model at a 32,768-token context window on a 2011 dual-core Sandy Bridge CPU hits three hard physical walls:

1. **DDR3 Memory Bandwidth Ceiling (~18–21 GB/s dual-channel)**:
   Token generation (decode) is almost purely memory-bandwidth-bound. Every generated token streams the full model weights *plus* the active KV cache from DDR3 RAM into the CPU. A 4B `Q4_K_M` model (~2.6 GB) with a populated 32k KV cache (~1.2–1.6 GB in `q8_0`) pushes ~4 GB per token through DDR3, dragging decode down to ~3–5 tok/s.
2. **Quadratic Attention & Prompt Prefill Latency (TTFT)**:
   Sandy Bridge has **AVX 1.0 (256-bit float add/mul without FMA)** and only **2 physical cores**. Evaluating a 15k–25k prompt at 32k context takes minutes before the very first token appears, breaking interactive coding flow.
3. **Small-Model Attention Dilution**:
   Compact 1.5B–4B models produce noticeably cleaner, more faithful C++ and Kotlin edits when their prompt contains **only** the exact target files plus a compact architectural map (3k–10k active tokens), rather than stuffing 25k+ tokens of loosely related files into a 32k window.

### The Dual-Lane Solution

Instead of forcing one heavy 32k session to do everything, **`dual-8k-16k-dev`** splits the entire repository into micro-modules (**every single source file `<= 2,500` est. tokens / ~8.2 KB**) and pairs them with two specialized local `llama-server` lanes:

| Dimension | Retired 32k Approach | **Lane 1: 2B @ 8k (Fast Single-File)** | **Lane 2: 3B @ 16k (Complex Multi-File)** |
|---|---|---|---|
| **Role** | One-size-fits-all | Map-aware single-file edits, bug fixes, tests, UI tweaks | Multi-file refactors, Desktop/Android core mirroring, JNI+Kotlin wiring |
| **Context (`--ctx-size`)** | 32,768 | **8,192** (`:8080`) | **16,384** (`:8081`) |
| **Maps Loaded** | 1 large map (~2.1k tok) | Tier-1 [`docs/AI_MAP.md`](AI_MAP.md) (`824` tok) | Tier-1 `AI_MAP.md` (`824` tok) + 1 Tier-2 `docs/maps/*.md` (`<= 1,080` tok) |
| **Source Files in Context** | 2–4 medium files | **1 file** (`<= 2,500` tok) | **2–4 related files** (`<= 9,500` tok total) |
| **Typical Model Size (`Q4_K_M`)** | ~2.6 GB | **~1.1–1.5 GB** | **~1.9–2.3 GB** |
| **`q8_0` KV Cache (`--parallel 1`)** | ~1.2–1.6 GB | **~120–240 MB** | **~350–650 MB** |
| **Total Server RAM** | ~4.2–4.8 GB | **~1.5–1.9 GB** | **~2.5–3.1 GB** |
| **Typical Prefill (TTFT)** | 45–180+ sec | **~4–15 sec** (near-instant with KV reuse!) | **~15–45 sec** (sub-5 s on follow-up turns) |
| **Expected Decode Speed (i5-2520M)** | ~3–5 tok/s | **~9–15 tok/s** | **~5–8 tok/s** |

---

## 2. How the `dual-8k-16k-dev` Codebase & 2-Tier Maps Fit 8k and 16k

Every source file (`.cpp`, `.hpp`, `.kt`, `.c`, `.h`, `.inc`) across all **4 applications** and **4 test suites** (**465 source files total**) has been modularized so that **no file exceeds 2,500 estimated tokens** (~8,250 bytes at a conservative `3.3 bytes/token` C++/Kotlin ratio).

### The 2-Tier Repository Map Hierarchy

Loading a giant monolithic repository map would eat half of an 8k context window. Instead, SandyR6 uses a **two-tier map system**, both automatically verified by `scripts/check_token_budget.py`:

1. **Tier 1 — Master Map ([`docs/AI_MAP.md`](AI_MAP.md), budget `<= 900` tok, actual `824` tok)**:
   - Always loaded read-only in **both** 2B @ 8k and 3B @ 16k sessions.
   - Contains hard hardware/protocol invariants (Sandy Bridge AVX 1.0, Android 16 KB ELF alignment, `src/core/` mirror rule, Halot R6 `.cxdlpv4` & `:18188` WiFi specs, Qt `AUTOMOC` rules), exact build/test/ISA-audit one-liners, and pointers to the 4 Tier-2 maps.
2. **Tier 2 — Subsystem Maps (`docs/maps/*.md`, budget `<= 1,400` tok each)**:
   - Load **only the single Tier-2 map** relevant to your task in **3B @ 16k** mode (or glance at it yourself to pick the exact 1 file to hand to **2B @ 8k**!):
     - [`docs/maps/core.md`](maps/core.md) (`1,080` tok) — Shared C++ Core (`src/core/` + Android NEON mirror)
     - [`docs/maps/desktop_ui_tests.md`](maps/desktop_ui_tests.md) (`942` tok) — Desktop Qt6 UI (`src/ui/`) & 21 Desktop Unit Tests (`tests/`)
     - [`docs/maps/android.md`](maps/android.md) (`889` tok) — Android Modeler GLES 3.2, JNI & Kotlin UI (`sandyr6-android/`)
     - [`docs/maps/companion.md`](maps/companion.md) (`771` tok) — Desktop & Android Halot R6 WiFi Companions (`sandyr6-companion*`)

### Exact Context Token Budgets

#### Lane 1: 2B @ 8k (`--ctx-size 8192`) — Single-File Map-Aware Budget
| Context Slot | Est. Tokens | Notes |
|---|---:|---|
| System prompt + tool/edit instructions | ~950 | Keep Aider `--map-tokens 0` so it never auto-scans the repo |
| Tier-1 Master Map (`docs/AI_MAP.md`) | `<= 900` | Currently `824` tok; pinned in KV cache via `--cache-reuse 256` |
| **1 Target Source File** (`.cpp`/`.hpp`/`.kt`) | `<= 2,500` | Guaranteed by `scripts/check_token_budget.py` |
| User instruction + 1–2 turns of chat history | ~750 | Clear history (`/clear`) when switching files |
| Model reasoning + **full-file rewrite** | `<= 2,800` | Fits an entire `whole` file rewrite (`<= 2,500` tok) + brief explanation |
| **Total Peak Context** | **~7,900** | **Fits cleanly inside `8,192` tokens with zero silent truncation!** |

> **Tip**: Because every file is `<= 2,500` tokens, if you need to edit a `.cpp` file *and* consult its `.hpp` header (typically 400–900 tokens) in the 2B fast lane, you can still fit `AI_MAP.md` (824) + `.hpp` (700) + `.cpp` (2,200) = 3,724 input tokens, leaving ~3,500 tokens for output!

#### Lane 2: 3B @ 16k (`--ctx-size 16384`) — Complex Multi-File Budget
| Context Slot | Est. Tokens | Notes |
|---|---:|---|
| System prompt + diff instructions | ~1,100 | `--map-tokens 0` |
| Tier-1 Master Map (`docs/AI_MAP.md`) | `<= 900` | Currently `824` tok |
| **1 Tier-2 Subsystem Map** (`docs/maps/*.md`) | `<= 1,400` | Actual `771–1,080` tok |
| **3–4 Related Source Files** (e.g., header + impl + mirror/JNI + test) | `<= 9,500` | 3–4 files at `<= 2,500` tok each |
| Multi-turn discussion + structured diffs | `<= 3,200` | Plenty of room for unified/search-replace diffs across all loaded files |
| **Total Peak Context** | **~16,100** | **Fits cleanly inside `16,384` tokens!** |

---

## 3. Step 1 — Building `llama-server` Strictly for Sandy Bridge AVX 1.0

**Do not use generic prebuilt `llama.cpp` binaries** (most Linux/Arch release binaries enable AVX2, FMA3, or F16C and will immediately crash with `Illegal instruction (core dumped)` / `SIGILL` on an Intel Core i5-2520M).

Compile `llama.cpp` from source with explicit Sandy Bridge flags so `ggml-cpu` generates pure **AVX 1.0 + SSE4.2 + POPCNT** instructions:

```bash
git clone https://github.com/ggml-org/llama.cpp.git ~/llama.cpp
cd ~/llama.cpp

cmake -B build-sandybridge -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_SHARED_LIBS=OFF \
  -DGGML_NATIVE=OFF \
  -DGGML_AVX=ON \
  -DGGML_AVX2=OFF \
  -DGGML_FMA=OFF \
  -DGGML_F16C=OFF \
  -DGGML_BMI2=OFF \
  -DGGML_AVX512=OFF \
  -DGGML_OPENMP=ON \
  -DGGML_CUDA=OFF \
  -DGGML_VULKAN=OFF \
  -DGGML_SYCL=OFF \
  -DLLAMA_CURL=OFF \
  -DCMAKE_C_FLAGS="-O3 -march=sandybridge -mavx -msse4.2 -mpopcnt -mno-avx2 -mno-fma -mno-f16c" \
  -DCMAKE_CXX_FLAGS="-O3 -march=sandybridge -mavx -msse4.2 -mpopcnt -mno-avx2 -mno-fma -mno-f16c"

cmake --build build-sandybridge --target llama-server llama-cli -j4
```

### Verify Zero Illegal Instructions (`objdump` Audit)

Before running a single model, confirm the binary contains **zero** AVX2, FMA3, or F16C instructions:

```bash
objdump -d ~/llama.cpp/build-sandybridge/bin/llama-server \
  | grep -cE '\b(vfmadd|vfmsub|vfnmadd|vfnmsub|vpgather|vpermd|vpermq|vpsllvd|vpsrlvd|vcvtph2ps|vcvtps2ph)\b'
```

- **Expected output**: `0`
- If it prints anything greater than `0`, double-check that `-DGGML_NATIVE=OFF` and `-DGGML_AVX2=OFF -DGGML_FMA=OFF -DGGML_F16C=OFF` were passed into a **fresh** build directory (delete `build-sandybridge/` and reconfigure).
- Notice `-DBUILD_SHARED_LIBS=OFF`: linking statically into a single `llama-server` executable makes the `objdump` check audit **100% of `ggml-cpu`** in one shot and prevents accidentally loading a system-wide AVX2 `libggml.so`.

---

## 4. Step 2 — Choosing GGUF Models & Quantizations for Both Lanes

### Quantization Rules for Sandy Bridge AVX 1.0 (No AVX2)

On Sandy Bridge, quantization choice affects **speed** just as much as RAM:
- **Best choice: `Q4_K_M` (4-bit K-quant medium)** — Optimal balance of DDR3 memory bandwidth, coding syntax accuracy, and fast AVX 1.0 dequantization.
- **Alternative for 2B fast lane: `Q5_K_M` or `Q6_K`** — A 2B model is already tiny (~1.2 GB at `Q4_K_M`, ~1.5 GB at `Q5_K_M`). Moving the 2B model up to `Q5_K_M` costs only ~250 MB extra RAM and noticeably reduces C++/Kotlin syntax typos!
- **Avoid `IQ4_XS` / `IQ3_XXS` / `IQ2_*` on Sandy Bridge**: Importance-matrix (`IQ*`) quants rely on lookup-table shuffles that run fast on AVX2 (`vpshufb` 256-bit) but stall on AVX 1.0 (128-bit integer lanes). Stick to **`Q4_K_M`**, **`Q5_K_M`**, or **`Q4_0`**.
- **Avoid `Q2_K` / `Q3_K_S` for code**: Below 4 bits, 2B–3B models frequently drop semicolons, invent C++ method names, or corrupt diff hunks.

### Recommended Model Pairings

Store your GGUF files in a clean directory such as `~/models/`:

| Lane | Model Class | Strong Offline Coding Candidates (GGUF) | Quant | Weight RAM | KV Cache (`q8_0`) | Total RAM |
|---|---|---|---|---:|---:|---:|
| **Lane 1: 2B @ 8k** | Fast Single-File Map-Aware | `Qwen3.5-2B-Instruct` / `Qwen3-1.7B` / `Qwen2.5-Coder-1.5B-Instruct` | `Q4_K_M` or `Q5_K_M` | ~1.2–1.5 GB | ~120–240 MB | **~1.6–1.9 GB** |
| **Lane 2: 3B @ 16k** | Complex Multi-File & Refactor | `Qwen2.5-Coder-3B-Instruct` / `Qwen3-3B` (or compact 3B–4B coder) | `Q4_K_M` | ~1.9–2.2 GB | ~350–650 MB | **~2.5–3.0 GB** |

> **Why `q8_0` KV cache instead of `f16` or `q4_0`?**
> - Standard `f16` KV cache doubles both RAM and memory-bandwidth reads during attention.
> - **`q8_0`** cuts KV cache size by **~50%** with virtually zero perplexity or code-accuracy loss.
> - **`q4_0`** saves more RAM, but on compact 2B/3B models at 8k–16k context it can degrade exact identifier recall (like `slicer_cxdlpv4_write_blocks.cpp` or `nativeEstimateSupportThicknessV2Json`). At 8k and 16k context, `q8_0` is already tiny (~150–600 MB), so **`q8_0` for both K and V** is the sweet spot.

---

## 5. Step 3 — 10 GB DDR3 RAM Budgeting (Simultaneous vs. Single-Slot)

Because 2B @ 8k and 3B @ 16k are so lean, you have **two clean ways** to run them on a 10 GB DDR3 machine:

### Mode A — Simultaneous Dual-Port (Recommended for Day-to-Day Desktop C++ Work)

Run **both** servers at once on localhost ports `:8080` (2B @ 8k) and `:8081` (3B @ 16k):

| Process / Consumer | Estimated RAM |
|---|---:|
| Arch Linux + Wayfire compositor + terminal/editor | ~1.0 GB |
| **`llama-server` Lane 1** (2B `Q5_K_M` @ 8k, `q8_0` KV, `--parallel 1`) | ~1.8 GB |
| **`llama-server` Lane 2** (3B `Q4_K_M` @ 16k, `q8_0` KV, `--parallel 1`) | ~2.7 GB |
| **Total Resident Baseline** | **~5.5 GB** |
| **Free Headroom** (for `ninja -j2`, `ctest`, SandyR6 GUI, browser) | **~4.5 GB** |

> **Important Build Tip in Mode A**: When both servers are running, build Desktop C++ with `cmake --build build -j2` (instead of `-j4`). Each `g++` translation unit peaks around ~350–500 MB, so `-j2` stays under ~1 GB and leaves 3.5 GB of clean headroom without touching swap!

### Mode B — Single-Slot Hot-Swap (Recommended During Android Gradle APK Builds)

Gradle (`assembleDebug --no-daemon`) + JDK 17 + NDK `clang++` can temporarily consume **~3.0–4.0 GB** of RAM. If you are building `sandyr6-android` or `sandyr6-companion-android` APKs:
- Stop the idle `llama-server` (or stop both during Gradle compilation), keeping peak system RAM safely under 7.5 GB.
- **Do NOT pass `--mlock`** to `llama-server` on a 10 GB machine when running dual-port or compiling! `--mlock` forbids the kernel from paging unused buffers and makes the Linux OOM-killer terminate your compiler or desktop shell first. Leave standard `mmap` enabled (the default in `llama-server`) and ensure Arch Linux has zram or a swapfile configured as a safety net.

---

## 6. Step 4 — Deep-Dive Into Every `llama-server` Flag

Every flag in the launch scripts below is tuned specifically for an **Intel Core i5-2520M (2C/4T, 3 MB L3 cache, AVX 1.0, 10 GB DDR3)**:

| Flag | Lane 1 (2B @ 8k) | Lane 2 (3B @ 16k) | Why This Exact Setting Matters on Sandy Bridge |
|---|---|---|---|
| `--host 127.0.0.1` | `127.0.0.1` | `127.0.0.1` | 100% offline loopback binding — zero LAN exposure. |
| `--port` | `8080` | `8081` | Clean separation so Aider can address both lanes simultaneously (including `--architect` + `--editor-model`). |
| `--alias` | `sandyr6-2b-8k` | `sandyr6-3b-16k` | Stable model ID returned by `/v1/models` regardless of which GGUF filename you upgrade to later. |
| `--ctx-size` | `8192` | `16384` | Matches our exact 8k single-file and 16k multi-file budgets. |
| `--parallel 1` | `1` | `1` | **CRITICAL**: Defaults in some builds allocate multiple slots (`--parallel 4`), silently multiplying KV cache RAM by 4× or dividing `--ctx-size` per slot by 4! Single-user local coding always wants `1`. |
| `--threads 2` | `2` | `2` | **Physical cores only** for token generation (decode). Decode is DDR3 memory-bandwidth-bound; using 4 Hyper-Threads causes L1/L2 cache thrashing and slows down Sandy Bridge decode by ~10–20%. |
| `--threads-batch 4` | `4` | `4` | **All 4 logical threads** for prompt processing (prefill). Prefill uses larger GEMM blocks where Hyper-Threading hides AVX 1.0 pipeline stalls and improves TTFT by ~15–25%. |
| `--batch-size 512` | `512` | `512` | Logical batch size per prefill step; keeps memory footprint modest. |
| `--ubatch-size 128` | `128` | `128` | Physical micro-batch tuned to Sandy Bridge's **3 MB L3 cache**, avoiding L3 eviction storms during 8k/16k prefill. |
| `--flash-attn on` | `on` | `on` | Eliminates `O(n²)` intermediate attention matrices in RAM during prefill and is **required** to quantize the V-cache (`--cache-type-v q8_0`). |
| `--cache-type-k q8_0` | `q8_0` | `q8_0` | Quantizes K-cache to 8-bit (~50% RAM & bandwidth reduction, near-lossless coding accuracy). |
| `--cache-type-v q8_0` | `q8_0` | `q8_0` | Quantizes V-cache to 8-bit (~50% RAM & bandwidth reduction; pairs with `--flash-attn on`). |
| `--cache-reuse 256` | `256` | `256` | **Massive UX win**: Reuses the cached KV prefix whenever a new prompt shares >= 256 leading tokens (your system prompt + `docs/AI_MAP.md` + unchanged files!). Cuts follow-up TTFT from 20+ seconds down to 2–4 seconds. |
| `--jinja` | enabled | enabled | Uses the GGUF's embedded Jinja chat template faithfully (important for Qwen2.5/Qwen3/Qwen3.5 system/user/assistant roles). |
| `--temp 0.15` | `0.15` | `0.20` | Low temperature keeps C++/Kotlin syntax, `#include` paths, and JNI signatures deterministic while still allowing clean problem-solving. |
| `--top-p 0.9 --top-k 40 --min-p 0.05` | same | same | Standard coding sampler guardrails preventing degenerate token loops. |
| `--repeat-penalty 1.05` | `1.05` | `1.05` | Light anti-repetition guard (never set > `1.15` for code, or it penalizes valid repeated C++ keywords like `const`, `std::`, `return`). |
| `--no-webui` *(optional)* | optional | optional | Saves a tiny bit of overhead if you only use CLI/Aider; omit if you like opening `http://127.0.0.1:8080` in a browser for quick tests. |

> **Special Note for "Thinking / Reasoning" Models (e.g., Qwen3 / Qwen3.5 with `<think>` tags)**:
> - In **Lane 1 (2B @ 8k)**, verbose chain-of-thought `<think>...</think>` blocks can consume 1,500–3,000 tokens before printing a single line of code, starving an 8k window! Pass **`--reasoning-budget 0`** (or `--chat-template-kwargs '{"enable_thinking":false}'` depending on your `llama.cpp` commit) on the 2B fast lane for crisp, immediate edits.
> - In **Lane 2 (3B @ 16k)**, you have 16k headroom: either leave thinking enabled with a bounded cap (e.g., `--reasoning-budget 1024`) for tricky multi-file debugging, or disable it when doing mechanical edits.

---

## 7. Step 5 — Ready-to-Run Launch Scripts (`:8080` & `:8081`)

Create these two executable scripts in `~/bin/` (or anywhere outside the git repo; do not commit local model paths into `dev-branch/`).

### 1. Fast Single-File Server — `~/bin/start-llama-2b-8k.sh` (Port `8080`)

```bash
#!/usr/bin/env bash
set -euo pipefail

LLAMA_SERVER="${LLAMA_SERVER:-$HOME/llama.cpp/build-sandybridge/bin/llama-server}"
MODEL="${MODEL_2B:-$HOME/models/qwen3.5-2b-instruct-q4_k_m.gguf}"

exec "$LLAMA_SERVER" \
  --model "$MODEL" \
  --alias "sandyr6-2b-8k" \
  --host 127.0.0.1 \
  --port 8080 \
  --ctx-size 8192 \
  --parallel 1 \
  --threads 2 \
  --threads-batch 4 \
  --batch-size 512 \
  --ubatch-size 128 \
  --flash-attn on \
  --cache-type-k q8_0 \
  --cache-type-v q8_0 \
  --cache-reuse 256 \
  --jinja \
  --temp 0.15 \
  --top-p 0.9 \
  --top-k 40 \
  --min-p 0.05 \
  --repeat-penalty 1.05
```

*(If your 2B GGUF is a thinking model and emits long `<think>` blocks, append `--reasoning-budget 0` to keep 8k edits fast and concise.)*

### 2. Complex Multi-File Server — `~/bin/start-llama-3b-16k.sh` (Port `8081`)

```bash
#!/usr/bin/env bash
set -euo pipefail

LLAMA_SERVER="${LLAMA_SERVER:-$HOME/llama.cpp/build-sandybridge/bin/llama-server}"
MODEL="${MODEL_3B:-$HOME/models/qwen2.5-coder-3b-instruct-q4_k_m.gguf}"

exec "$LLAMA_SERVER" \
  --model "$MODEL" \
  --alias "sandyr6-3b-16k" \
  --host 127.0.0.1 \
  --port 8081 \
  --ctx-size 16384 \
  --parallel 1 \
  --threads 2 \
  --threads-batch 4 \
  --batch-size 512 \
  --ubatch-size 128 \
  --flash-attn on \
  --cache-type-k q8_0 \
  --cache-type-v q8_0 \
  --cache-reuse 256 \
  --jinja \
  --temp 0.20 \
  --top-p 0.9 \
  --top-k 40 \
  --min-p 0.05 \
  --repeat-penalty 1.05
```

### 3. Verify Both Servers Are Healthy

```bash
chmod +x ~/bin/start-llama-2b-8k.sh ~/bin/start-llama-3b-16k.sh

# Check Lane 1 (2B @ 8k)
curl -s http://127.0.0.1:8080/health
curl -s http://127.0.0.1:8080/v1/models

# Check Lane 2 (3B @ 16k)
curl -s http://127.0.0.1:8081/health
curl -s http://127.0.0.1:8081/v1/models
```

Each `/health` endpoint should return `{"status":"ok"}`.

---

## 8. Step 6 — Connecting Aider (Fast Lane, Complex Lane & Architect/Editor Hybrid)

### Optional: Register Exact Context Limits in Aider Metadata

Create `~/.aider.model.metadata.json` so Aider knows the exact `8192` and `16384` context limits (and won't print unknown-model warnings or try to cram 32k of history into an 8k server):

```json
{
  "openai/sandyr6-2b-8k": {
    "max_tokens": 3072,
    "max_input_tokens": 8192,
    "max_output_tokens": 3072,
    "input_cost_per_token": 0,
    "output_cost_per_token": 0,
    "litellm_provider": "openai",
    "mode": "chat"
  },
  "openai/sandyr6-3b-16k": {
    "max_tokens": 4096,
    "max_input_tokens": 16384,
    "max_output_tokens": 4096,
    "input_cost_per_token": 0,
    "output_cost_per_token": 0,
    "litellm_provider": "openai",
    "mode": "chat"
  }
}
```

### Workflow 1 — Fast Single-File Map-Aware Session (`2B @ 8k` on `:8080`)

Use this for 80% of daily work: tweaking a single UI panel, fixing a bug in one `.cpp`/`.kt` module, updating a unit test, or adjusting a preset.

```bash
cd /home/alia/Documents/Repos/sandy_r6/dev-branch

OPENAI_API_BASE=http://127.0.0.1:8080/v1 \
OPENAI_API_KEY=local-sandyr6 \
aider \
  --model openai/sandyr6-2b-8k \
  --model-metadata-file ~/.aider.model.metadata.json \
  --map-tokens 0 \
  --edit-format whole \
  --no-auto-commits \
  --read docs/AI_MAP.md \
  src/ui/main_window_docks_slicer.cpp
```

**Why these Aider flags matter for 2B @ 8k**:
- `--map-tokens 0`: Disables Aider's automatic tree-sitter repo map (which otherwise wastes 1k–4k tokens scanning all 465 files). Our curated `docs/AI_MAP.md` (`824` tok) gives far better signal in fewer tokens.
- `--edit-format whole`: Small 2B models frequently make subtle whitespace/line-number mistakes with `udiff` or `diff` blocks, causing failed patch retries. Because every SandyR6 file is **`<= 2,500` tokens**, returning the full updated file (`whole`) fits comfortably inside `8,192` tokens and succeeds cleanly on the first try!
- `--no-auto-commits`: Lets you run `check_token_budget.py`, `ninja`, and `ctest` before committing.
- **Switching files**: Run `/drop <old_file>`, `/clear`, then `/add <new_file>` — `docs/AI_MAP.md` stays pinned in `--read` and cached in `llama-server`'s KV prefix!

### Workflow 2 — Complex Multi-File Session (`3B @ 16k` on `:8081`)

Use this whenever a task spans **2–4 files** (e.g., adding a new `src/core/` feature + mirroring it to `sandyr6-android/app/src/main/cpp/core/` + adding a unit test, or wiring a new JNI method from `jni_*.cpp` to `NativeEngine.kt` and a Kotlin tab controller):

```bash
cd /home/alia/Documents/Repos/sandy_r6/dev-branch

OPENAI_API_BASE=http://127.0.0.1:8081/v1 \
OPENAI_API_KEY=local-sandyr6 \
aider \
  --model openai/sandyr6-3b-16k \
  --model-metadata-file ~/.aider.model.metadata.json \
  --map-tokens 0 \
  --edit-format diff \
  --no-auto-commits \
  --read docs/AI_MAP.md \
  --read docs/maps/core.md \
  src/core/slicer_print_estimate.cpp \
  sandyr6-android/app/src/main/cpp/core/slicer_print_estimate.cpp \
  tests/test_slicer_print_est.cpp
```

*(Swap `docs/maps/core.md` for `docs/maps/desktop_ui_tests.md`, `docs/maps/android.md`, or `docs/maps/companion.md` depending on the subsystem.)*

### Workflow 3 — Hybrid Architect (`3B @ 16k`) + Editor (`2B @ 8k`) Mode

When both servers are running simultaneously (`:8080` and `:8081`), you can even combine them via a tiny local OpenAI-compatible router (e.g., `litellm` proxy or separate `--openai-api-base` model definitions) OR use the zero-dependency two-terminal pattern:
1. **Terminal A (3B @ 16k on `:8081`)**: Ask in `/ask` mode with `docs/AI_MAP.md` + `docs/maps/<subsystem>.md` + headers to design the exact cross-file plan (function signatures, CMake entries, invariants).
2. **Terminal B (2B @ 8k on `:8080`)**: Apply each single-file edit rapidly one file at a time with `--edit-format whole`.

### Workflow 4 — Zero-Dependency Direct HTTP Harness (`scripts/sandy_ai.py`, No LiteLLM!)

If you want to bypass Aider/LiteLLM completely (saving ~300 MB RAM and ~1,000 tokens of system prompt while keeping full live SSE streaming on `:8080` and `:8081`), use the built-in Python standard-library harness **`scripts/sandy_ai.py`**:

```bash
cd /home/alia/Documents/Repos/sandy_r6/dev-branch

# Lane 1: Fast single-file 2B @ 8k (:8080, auto-loads docs/AI_MAP.md)
python3 scripts/sandy_ai.py --lane 2b src/ui/main_window_docks_slicer.cpp

# Lane 2: Complex multi-file 3B @ 16k (:8081, loads docs/AI_MAP.md + docs/maps/core.md)
python3 scripts/sandy_ai.py --lane 3b --map core \
  src/core/slicer_print_estimate.cpp \
  sandyr6-android/app/src/main/cpp/core/slicer_print_estimate.cpp \
  tests/test_slicer_print_est.cpp
```

Inside `sandy_ai.py`:
- `/lane 2b` or `/lane 3b` switches live between `:8080` and `:8081` mid-session.
- `/map core|ui|android|companion|none` swaps the Tier-2 subsystem map cleanly.
- `/add`, `/drop`, `/read`, `/files` manage files with a live token meter (`est / 8192` or `est / 16384`).
- `/ask <question>` queries without emitting file edits; `/run <cmd>` + `/fix` runs Ninja/`ctest` and feeds errors back.
- `/check` runs `scripts/check_token_budget.py`, and every proposed edit shows a colorized diff + 2,500-token file warning before writing (`[y/N/a]`).
- Streams both `content` and `reasoning_content` directly from `llama-server` and prints real `cache_n` / `prefill` / `gen` tok/s stats (or toggle `/stream` / `--no-stream` anytime).

### Quick Lane Decision Matrix

| Task | Recommended Lane | Maps to Load | Edit Format |
|---|---|---|---|
| Fix bug / tweak UI in 1 `.cpp` or `.kt` file | **Lane 1 (`2B @ 8k`)** | `docs/AI_MAP.md` | `whole` |
| Add a unit test inside an existing `tests/*.cpp` | **Lane 1 (`2B @ 8k`)** | `docs/AI_MAP.md` | `whole` |
| Edit 1 `.cpp` + read its `.hpp` header | **Lane 1 (`2B @ 8k`)** | `docs/AI_MAP.md` | `whole` |
| Change a `src/core/` API + Desktop UI + Android mirror | **Lane 2 (`3B @ 16k`)** | `docs/AI_MAP.md` + `docs/maps/core.md` | `diff` |
| Wire a new JNI call (`jni_*.cpp` + `NativeEngine.kt` + Tab) | **Lane 2 (`3B @ 16k`)** | `docs/AI_MAP.md` + `docs/maps/android.md` | `diff` |
| Modify Halot R6 WiFi protocol across Desktop + Android Companion | **Lane 2 (`3B @ 16k`)** | `docs/AI_MAP.md` + `docs/maps/companion.md` | `diff` |

---

## 9. Step 7 — Post-Edit Verification & Splitting New Code

After **every** AI-assisted edit session, run the verification pipeline from `dev-branch/`:

```bash
# 1. Verify EVERY source file <= 2,500 est. tok & AI maps <= 900 / 1,400 tok
python3 scripts/check_token_budget.py

# 2. Rebuild & test Desktop Modeler (use -j2 if both llama-servers are running)
cmake --build build -j2 && ctest --test-dir build --output-on-failure

# 3. Verify ZERO illegal AVX2/FMA/F16C instructions crept in
objdump -d build/sandyr6 \
  | grep -cE '\b(vfmadd|vfmsub|vfnmadd|vfnmsub|vpgather|vpermd|vpermq|vpsllvd|vpsrlvd)\b'
# Must print: 0

# 4. If you touched Desktop Companion:
cmake --build sandyr6-companion/build -j2 && ctest --test-dir sandyr6-companion/build --output-on-failure

# 5. If you touched src/core/, mirror it to Android & run Android host tests:
#    (Never copy avx_math* or memory_budget* to Android!)
cmake --build sandyr6-android/build-host -j2 && ctest --test-dir sandyr6-android/build-host --output-on-failure
```

### What To Do When a File Approaches 2,500 Tokens (~8,250 Bytes)

If `python3 scripts/check_token_budget.py` flags a file over `2,500` est. tokens:
1. **C++ files**: Extract cohesive helper functions or methods into a sibling `.cpp` (sharing an existing `*_internal.hpp` if needed) and register the new `.cpp` in the corresponding `CMakeLists.txt`. Remember: Qt `Q_OBJECT` classes stay in their `.hpp` listed in `CMakeLists.txt`, and `src/core/` splits must be mirrored into `sandyr6-android/app/src/main/cpp/core/` + its `CMakeLists.txt`.
2. **Kotlin files**: Extract methods into a sibling `.kt` file using Kotlin `internal fun MyClass.myMethod(...)` extension functions (changing touched `private` members to `internal`). No caller changes are required.
3. **Update the Tier-2 Map**: Add the new filename in one short entry inside the appropriate `docs/maps/*.md` file and re-run `python3 scripts/check_token_budget.py` to confirm all 5 maps remain under budget (`<= 900` / `<= 1,400` tok).

---

## 10. Step 8 — Troubleshooting on Legacy Sandy Bridge Hardware

- **`litellm.InternalServerError` in Aider when connecting to `llama-server`**:
  - Newer `llama-server` builds emit SSE streaming chunks (such as `reasoning_content`, `timings`, or different final-chunk usage ordering) that can trip LiteLLM's OpenAI SSE parser — or long Sandy Bridge prefills can stall a streaming read.
  - **Fix in Aider**: Pass `--no-stream --openai-api-base http://127.0.0.1:8081/v1 --openai-api-key local --map-tokens 0` (forces a single clean JSON response instead of SSE).
  - **Or switch to `scripts/sandy_ai.py`**: Talks directly to `llama-server` over HTTP with native SSE + `reasoning_content` support and zero LiteLLM dependency.
- **`Illegal instruction (core dumped)` (`SIGILL`) on startup**:
  `llama-server` was built with AVX2, FMA3, or F16C. Re-run the clean CMake build in [Section 3](#3-step-1--building-llama-server-strictly-for-sandy-bridge-avx-10) into a fresh directory and verify `objdump` prints `0`.
- **Every follow-up prompt is slow (re-evaluating the entire prompt from token 0)**:
  Check `llama-server`'s terminal output for `slot update_slots: ... n_past = ...`. If `n_past` resets to `0` every turn:
  - Ensure `--cache-reuse 256` is enabled.
  - Ensure `--parallel 1` is set.
  - Avoid modifying `docs/AI_MAP.md` mid-session (it sits at the front of the prompt so KV cache reuse stays hot across turns).
- **2B model gets cut off mid-file or loops inside `<think>`**:
  - Add `--reasoning-budget 0` to `start-llama-2b-8k.sh`.
  - Keep only **1** editable source file loaded in the 2B @ 8k session and run `/clear` in Aider before switching to a different file.
- **System freezes or OOMs during Android Gradle builds**:
  - Stop one or both `llama-server` processes before running `gradle assembleDebug --no-daemon`, and confirm you did **not** pass `--mlock`.
  - On Desktop C++ builds while both servers are active, always pass `-j2` instead of `-j4`.
- **Laptop thermal throttling (i5-2520M drops from 3.0 GHz Turbo down to 800 MHz)**:
  - Keep `--threads 2` during generation (less heat than 4 threads at higher decode speed!).
  - Monitor frequencies with `watch -n1 "grep MHz /proc/cpuinfo"` during long 3B @ 16k sessions; clean heatsink fins / use a flat desk surface so Sandy Bridge holds steady all-core Turbo (~2.8–3.0 GHz).
