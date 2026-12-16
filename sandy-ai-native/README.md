# `sandy-ai` — Project- & Model-Agnostic Native C++20/POSIX Split-Pane Coding TUI

> **Branch**: `agnostic-native-tui` (branched from `native-c-tui`)
> **Backends**: Any OpenAI-compatible HTTP endpoint — `llama-server` (`llama.cpp`), **Ollama**, **vLLM**, **LM Studio**, LiteLLM/proxies (auto-detects `llama.cpp` extensions vs strict standard OpenAI mode)
> **Dependencies**: **Zero** external libraries — pure POSIX (`termios`, `poll`, `socket`) + C++20 stdlib (`~650 KB` binary, `~2–4 MB` RSS, `~3 ms` startup)
> **Build Presets**: Portable (`-DSANDY_AI_ARCH=portable`, default), Sandy Bridge AVX 1.0 (`-DSANDY_AI_ARCH=sandybridge`, `0` AVX2/FMA), or Host Native (`-DSANDY_AI_ARCH=native`)

---

## Core Architecture (Preserved & Generalized)
- **Project-Agnostic Workspace Engine**:
  - Automatically finds the nearest `.git` workspace root (or `--root <dir>` / current working directory).
  - Auto-discovers optional project instructions if present (`.sandy-ai.md`, `AGENTS.md`, `CLAUDE.md`, `AI_MAP.md`, `docs/AI_MAP.md`, disableable via `--no-auto-map`), plus arbitrary repeatable `--map <path>` / `/map <path|none>` and `--system <file>`.
  - Configurable `/check [cmd]` and optional `--max-file-tokens <N>` budget warning (`0` = off by default).
- **Model- & Endpoint-Agnostic Engine**:
  - Zero-dependency INI profiles loaded from `~/.config/sandy-ai/config.ini` and `<repo>/.sandy-ai.conf` (see [`sandy-ai.conf.example`](sandy-ai.conf.example)), plus env overrides (`OPENAI_API_BASE` / `SANDY_AI_URL`, `OPENAI_API_KEY` / `SANDY_AI_API_KEY`, `SANDY_AI_MODEL`, `SANDY_AI_CTX`, `SANDY_AI_BACKEND`, `SANDY_AI_PROFILE`).
  - Live switching without restarting: `/profile [name]`, `/model [id]`, `/url <base>`, `/ctx <tokens>`, `/backend auto|llamacpp|openai`.
  - **Protocol Auto-Detection (`--backend auto`)**:
    - **`llamacpp`**: Enables `DRY` anti-repetition params, `return_progress: true` SSE prefill telemetry, `/props` `n_ctx` auto-detection, and auto-disabling 1 Hz `/slots` fallback.
    - **`openai`**: Sends strictly standard OpenAI Chat Completions JSON (`stream_options.include_usage`), parses `usage` + `prompt_tokens_details.cached_tokens`, and supports `reasoning_content`, `reasoning`, and inline `<think>...</think>` tags across any model family.
- **Double-Buffered Split-Pane Native TUI**:
  - Scrollable Markdown & colorized diff transcript (`PgUp`/`PgDn`/SGR mouse wheel), live analytics & file sidebar (`F2`), bottom live prefill/decode/RAM status bar, and `[y]es / [n]o / [a]ll` edit confirmation modal.
  - **Visual Aider-Like Autocomplete Popup**: Live floating bordered dropdown anchored above the input divider with fuzzy subsequence/basename/prefix ranking, `~tok` hints, and context-aware suggestions for `/command`, `/profile`, `/model`, `/backend`, `/drop` (loaded files), `/map`, and repo filepaths (`Tab`/`Shift+Tab`/`Up`/`Down`/`Enter`/`Esc`).
  - **Full Session Dump (`/dump [path]`)**: Exports config, maps, files, analytics, full transcript, raw LLM history, and last `/run`/`/check` output to a sandboxed `.txt` file (default `.sandy-ai/session-YYYYMMDD-HHMMSS.txt`).
- **3-Tier Markdown (`.md`) & Edit Parser + 4-Layer Anti-Repetition Guardrails + `/undo` Rollback**:
  - Dynamic `safe_fence()`, nested-fence `.md` unwrapping, `<<<FILE>>>`/`<<<REPLACE>>>` (EOF-tolerant), natural-language write targets, client-side live `LoopGuard` (cycles, incrementing lists, stanzas, `--max-think`), clean tail trim, and history anti-poisoning.

---

## Build & Test

```bash
# Portable release build (default; works on any POSIX x86-64 / ARM64 host, 0 AVX2/FMA)
cmake -S sandy-ai-native -B sandy-ai-native/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build sandy-ai-native/build -j4
ctest --test-dir sandy-ai-native/build --output-on-failure

# Optional: Sandy Bridge AVX 1.0 preset (for legacy Intel Core i5-2520M etc.)
cmake -S sandy-ai-native -B sandy-ai-native/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DSANDY_AI_ARCH=sandybridge
```

## Quick Examples

```bash
# 1. Local llama-server (auto-detects model, n_ctx, DRY & live prefill progress)
./sandy-ai --url http://127.0.0.1:8080/v1 src/main.cpp

# 2. Local Ollama (strict OpenAI mode, any model)
./sandy-ai --url http://127.0.0.1:11434/v1 --model qwen2.5-coder:7b --ctx 32768 --backend openai

# 3. Local vLLM or LM Studio via saved INI profile
./sandy-ai --profile vllm --auto README.md

# 4. Authenticated OpenAI-compatible proxy + one-shot scripted query
OPENAI_API_KEY=sk-... ./sandy-ai --url http://127.0.0.1:4000/v1 --model my-model --oneshot "Explain src/app.py"
```

## Keybindings & Slash Commands
- **Keys**: `Enter` send (or accept navigated popup item) · `Alt+Enter` / `Ctrl+J` newline · `Tab` / `Shift+Tab` autocomplete popup · `Up`/`Down` popup pick or history · `Esc` close popup · `PgUp`/`PgDn` or Mouse Wheel scroll · `F2` toggle sidebar · `Ctrl+C` cancel stream / clear input · `Ctrl+D` exit.
- **Commands**: `/add`, `/add!` *(create new)*, `/read`, `/drop`, `/find`, `/write <path> <msg>`, `/save <path>`, `/dump [path]`, `/auto`, `/undo`, `/profile [name]`, `/model [id]`, `/url <base>`, `/ctx <N>`, `/backend auto|llamacpp|openai`, `/map <path|none>`, `/ask`, `/files`, `/stats`, `/analytics`, `/guard [dry|loop|N]`, `/run <cmd>`, `/check [cmd]`, `/fix`, `/sidebar`, `/stream`, `/clear`, `/health`, `/help`, `/quit`.
