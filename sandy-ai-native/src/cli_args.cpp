#include "paths.hpp"

#include <cstdlib>
#include <iostream>

namespace sai {

const char* kSystemBasePrompt =
    "You are a concise, precise software engineering assistant working inside the user's repository.\n"
    "Respect any project context/instructions provided below.\n"
    "When asked to write, create, or edit any file (including .md files), output valid edit blocks using one of these exact formats:\n\n"
    "1) Whole-file write/replacement (preferred for new files, small files, and .md files):\n"
    "<<<FILE relative/path/to/file>>>\n"
    "<complete updated file contents — do NOT wrap in an extra outer code fence>\n"
    "<<<END>>>\n\n"
    "2) Targeted search/replace (for surgical edits in existing files):\n"
    "<<<REPLACE relative/path/to/file>>>\n"
    "<<<SEARCH>>>\n"
    "<exact existing lines>\n"
    "<<<WITH>>>\n"
    "<new lines>\n"
    "<<<END>>>\n\n"
    "Never use placeholders like \"// ... existing code ...\". If only answering a question, reply normally without edit blocks.";

void print_cli_usage() {
    std::cout
        << "Usage: sandy-ai [options] [files...]\n"
        << "Project- & Model-Agnostic Native C++20/POSIX Split-Pane Coding TUI\n\n"
        << "  --profile <name>        Model profile from ~/.config/sandy-ai/config.ini or .sandy-ai.conf\n"
        << "  --url <url>             OpenAI-compatible base URL [default: http://127.0.0.1:8080/v1]\n"
        << "  --model <id>            Model ID/alias (auto-discovered from /v1/models if omitted)\n"
        << "  --api-key <key>         Optional Bearer API key (or env OPENAI_API_KEY / SANDY_AI_API_KEY)\n"
        << "  --backend <mode>        Protocol: auto | llamacpp | openai [default: auto]\n"
        << "  --ctx <int>             Context token budget (auto-probed on llama-server if omitted)\n"
        << "  --root <dir>            Workspace root directory (default: nearest .git or cwd)\n"
        << "  --map <path>            Load a project context/map file (repeatable)\n"
        << "  --no-auto-map           Skip auto-loading AGENTS.md / CLAUDE.md / AI_MAP.md\n"
        << "  --system <path>         Append custom system prompt file\n"
        << "  --check-cmd <cmd>       Command executed by /check\n"
        << "  --max-file-tokens <N>   Warn when edited file exceeds N est. tokens [default: 0=off]\n"
        << "  --read <path>           Add read-only reference file (repeatable)\n"
        << "  --auto, -y              Write parsed edits directly without [y/N] confirmation\n"
        << "  --plain                 Classic scrolling terminal (disable full-screen TUI)\n"
        << "  --oneshot <prompt>      Run one prompt non-interactively and exit\n"
        << "  --temp <float>          Sampling temperature [default: 0.20]\n"
        << "  --max-tokens <int>      Max output tokens [default: 3072]\n"
        << "  --max-think <int>       Max <think> tokens before abort [default: 1024, 0=off]\n"
        << "  --no-stream             Disable SSE streaming (single JSON response)\n"
        << "  --no-dry                Disable llama.cpp DRY anti-repetition sampler params\n"
        << "  --no-loop-guard         Disable client-side live repetition loop detector\n"
        << "  --no-analytics          Disable live prefill progress & RAM telemetry\n"
        << "  --timeout <sec>         Socket read timeout in seconds [default: 900]\n"
        << "  -h, --help              Show this help\n";
}

bool parse_cli_args(int argc, char** argv, CliConfig& cfg, std::string& err) {
    auto next_val = [&](int& i, std::string& out) -> bool {
        if (i + 1 >= argc) { err = std::string("Missing value for ") + argv[i]; return false; }
        out = argv[++i];
        return true;
    };
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        std::string v;
        if (a == "-h" || a == "--help") { cfg.show_help = true; return true; }
        else if (a == "--profile") { if (!next_val(i, cfg.profile)) return false; }
        else if (a == "--root") { if (!next_val(i, cfg.root_override)) return false; }
        else if (a == "--url") { if (!next_val(i, cfg.url_override)) return false; }
        else if (a == "--model") { if (!next_val(i, cfg.model_override)) return false; }
        else if (a == "--api-key") { if (!next_val(i, cfg.api_key_override)) return false; }
        else if (a == "--backend") { if (!next_val(i, cfg.backend_override)) return false; }
        else if (a == "--system") { if (!next_val(i, cfg.system_prompt_file)) return false; }
        else if (a == "--check-cmd") { if (!next_val(i, cfg.check_cmd_override)) return false; }
        else if (a == "--map") { if (!next_val(i, v)) return false; cfg.map_args.push_back(v); }
        else if (a == "--read") { if (!next_val(i, v)) return false; cfg.read_files.push_back(v); }
        else if (a == "--oneshot") { if (!next_val(i, cfg.oneshot_prompt)) return false; cfg.plain = true; }
        else if (a == "--ctx") { if (!next_val(i, v)) return false; cfg.ctx_override = std::atoi(v.c_str()); }
        else if (a == "--max-file-tokens") { if (!next_val(i, v)) return false; cfg.max_file_tokens_override = std::max(0, std::atoi(v.c_str())); }
        else if (a == "--temp") { if (!next_val(i, v)) return false; cfg.temp_override = std::atof(v.c_str()); }
        else if (a == "--max-tokens") { if (!next_val(i, v)) return false; cfg.max_tokens = std::atoi(v.c_str()); }
        else if (a == "--max-think") { if (!next_val(i, v)) return false; cfg.max_think = std::atoi(v.c_str()); }
        else if (a == "--timeout") { if (!next_val(i, v)) return false; cfg.timeout_s = std::atoi(v.c_str()); }
        else if (a == "--no-auto-map") cfg.auto_map = false;
        else if (a == "--auto" || a == "-y") cfg.auto_write = true;
        else if (a == "--plain") cfg.plain = true;
        else if (a == "--no-stream") cfg.stream = false;
        else if (a == "--no-dry") cfg.use_dry = false;
        else if (a == "--no-loop-guard") cfg.loop_guard = false;
        else if (a == "--no-analytics") cfg.analytics = false;
        else if (!a.empty() && a[0] == '-') { err = "Unknown flag: " + a; return false; }
        else cfg.edit_files.push_back(a);
    }
    return true;
}

} // namespace sai
