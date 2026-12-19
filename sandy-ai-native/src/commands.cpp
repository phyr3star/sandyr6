#include "commands.hpp"

#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <sys/wait.h>

namespace sai {

bool execute_file_slash_command(Session& sess, const std::string& cmd, const std::string& arg, SlashOutcome& out);

const std::vector<std::string>& slash_command_list() {
    static const std::vector<std::string> kCmds = {
        "/add", "/add!", "/analytics", "/ask", "/auto", "/backend", "/check", "/clear",
        "/ctx", "/drop", "/dump", "/files", "/find", "/fix", "/guard", "/health",
        "/help", "/map", "/model", "/profile", "/quit", "/read", "/run", "/save",
        "/sidebar", "/stats", "/stream", "/undo", "/url", "/write"
    };
    return kCmds;
}

std::string run_shell_capture(const fs::path& cwd, const std::string& cmd, int& exit_code) {
    std::string full = "cd \"" + cwd.string() + "\" && " + cmd + " 2>&1";
    FILE* pipe = ::popen(full.c_str(), "r");
    if (!pipe) { exit_code = -1; return "Failed to spawn shell command."; }
    std::string out;
    char buf[1024];
    while (std::fgets(buf, sizeof(buf), pipe) != nullptr) {
        out.append(buf);
        if (out.size() > 65536) out.erase(0, out.size() - 32768);
    }
    int st = ::pclose(pipe);
    exit_code = WIFEXITED(st) ? WEXITSTATUS(st) : st;
    return out;
}

static std::string help_text() {
    return
        "  /add <path|name>       Add editable file (fuzzy/cwd-aware; /add! creates new)\n"
        "  /read <path|name>      Add read-only reference file\n"
        "  /drop <path>           Remove file from session\n"
        "  /find <pattern>        Search workspace files by name/substring\n"
        "  /write <path> <msg>    Prompt model & write directly to <path>\n"
        "  /save <path>           Save last model reply cleanly into <path>\n"
        "  /dump [path]           Dump full session (config/stats/transcript/history) to .txt\n"
        "  /auto | /undo          Toggle direct auto-write or undo last write\n"
        "  /profile [name]        List or switch INI model profile\n"
        "  /model [id]            List endpoint models or switch active model ID\n"
        "  /url <http://.../v1>   Switch OpenAI-compatible API base URL live\n"
        "  /ctx <tokens>          Set active context token budget live\n"
        "  /backend <mode>        Protocol: auto | llamacpp | openai\n"
        "  /map <path|none>       Load any repo context/map file or clear maps\n"
        "  /ask <question>        Ask without editing files\n"
        "  /files | /stats        Show context breakdown or session analytics\n"
        "  /analytics             Toggle live prefill progress & RAM telemetry\n"
        "  /guard [dry|loop|N]    Toggle DRY/loop guard or set max-think N\n"
        "  /run <cmd> | /fix      Run shell command & send error output to model\n"
        "  /check [cmd]           Run configured check command (or set & run <cmd>)\n"
        "  /sidebar | /stream     Toggle right sidebar (F2) or SSE streaming\n"
        "  /clear | /health       Clear chat history or probe active endpoint & profiles\n"
        "  /quit                  Exit cleanly (or Ctrl+D)";
}

SlashOutcome execute_slash_command(Session& sess, const std::string& line) {
    SlashOutcome out;
    std::size_t sp = line.find_first_of(" \t");
    std::string cmd = (sp == std::string::npos) ? line : line.substr(0, sp);
    std::string arg = (sp == std::string::npos) ? "" : line.substr(sp + 1);
    while (!arg.empty() && (arg.front() == ' ' || arg.front() == '\t')) arg.erase(arg.begin());
    for (char& c : cmd) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    if (cmd == "/quit" || cmd == "/exit" || cmd == "/q") { out.action = SlashOutcome::Action::Quit; return out; }
    if (cmd == "/help") {
        sess.push_log(MsgRole::System, "help", help_text());
    } else if (cmd == "/sidebar") {
        out.action = SlashOutcome::Action::ToggleSidebar;
    } else if (cmd == "/clear") {
        sess.history.clear();
        sess.push_log(MsgRole::Info, "clear", "History cleared (context maps & files kept).");
    } else if (cmd == "/stream") {
        sess.stream = !sess.stream;
        sess.push_log(MsgRole::Info, "stream", std::string("SSE streaming: ") + (sess.stream ? "ON" : "OFF"));
    } else if (cmd == "/auto") {
        sess.auto_write = !sess.auto_write;
        sess.push_log(MsgRole::Info, "auto", std::string("Direct auto-write: ") + (sess.auto_write ? "ON (/undo reverts)" : "OFF (confirm [y/N])"));
    } else if (cmd == "/analytics") {
        sess.analytics = !sess.analytics;
        sess.push_log(MsgRole::Info, "analytics", std::string("Live analytics: ") + (sess.analytics ? "ON" : "OFF"));
    } else if (cmd == "/guard") {
        if (arg == "dry") sess.use_dry = !sess.use_dry;
        else if (arg == "loop") sess.loop_guard = !sess.loop_guard;
        else if (!arg.empty() && std::isdigit(static_cast<unsigned char>(arg[0]))) sess.max_think = std::atoi(arg.c_str());
        sess.push_log(MsgRole::Info, "guard", "DRY=" + std::string(sess.use_dry ? "ON" : "OFF") +
            " | loop=" + (sess.loop_guard ? "ON" : "OFF") + " | max-think=" + std::to_string(sess.max_think));
    } else if (cmd == "/profile") {
        if (arg.empty()) {
            std::ostringstream ss;
            ss << "Active profile: " << sess.profile_name << "\nAvailable profiles:\n";
            for (const auto& [k, p] : sess.config.profiles) {
                ss << "  " << (k == sess.profile_name ? "* " : "  ") << k << " -> " << p.url
                   << " (model=" << (p.model.empty() ? "auto" : p.model) << ", ctx=" << p.ctx
                   << ", backend=" << backend_mode_name(p.backend) << ")\n";
            }
            sess.push_log(MsgRole::System, "profile", ss.str());
        } else {
            sess.push_log(MsgRole::Info, "profile", sess.switch_profile(arg));
        }
    } else if (cmd == "/model") {
        if (arg.empty()) {
            sess.probe_endpoint(false);
            std::ostringstream ss;
            ss << "Active model: " << (sess.model.empty() ? "(auto)" : sess.model) << "\nEndpoint models:\n";
            for (const auto& m : sess.available_models) ss << "  " << (m == sess.model ? "* " : "  ") << m << "\n";
            if (sess.available_models.empty()) ss << "  (none reported by " << sess.url << "/models)\n";
            sess.push_log(MsgRole::System, "model", ss.str());
        } else {
            sess.model = arg;
            sess.push_log(MsgRole::Info, "model", "Switched active model to: " + sess.model);
        }
    } else if (cmd == "/url") {
        if (arg.empty()) sess.push_log(MsgRole::Info, "url", "Active URL: " + sess.url);
        else sess.push_log(MsgRole::Info, "url", sess.switch_url(arg));
    } else if (cmd == "/ctx") {
        int c = std::atoi(arg.c_str());
        if (c > 0) { sess.ctx = c; sess.ctx_explicit = true; sess.push_log(MsgRole::Info, "ctx", "Context budget set to " + std::to_string(c) + " tok."); }
        else sess.push_log(MsgRole::Info, "ctx", "Current context budget: " + std::to_string(sess.ctx) + " tok. Usage: /ctx <tokens>");
    } else if (cmd == "/backend") {
        if (arg.empty()) {
            sess.push_log(MsgRole::Info, "backend", "Backend: " + backend_mode_name(sess.resolved_backend) +
                " (pref=" + backend_mode_name(sess.backend_pref) + "). Usage: /backend auto|llamacpp|openai");
        } else {
            sess.backend_pref = parse_backend_mode(arg);
            if (sess.backend_pref == BackendMode::Auto) sess.push_log(MsgRole::Info, "backend", sess.probe_endpoint(false));
            else {
                sess.resolved_backend = sess.backend_pref;
                sess.push_log(MsgRole::Info, "backend", "Backend protocol set to: " + backend_mode_name(sess.resolved_backend));
            }
        }
    } else if (!execute_file_slash_command(sess, cmd, arg, out)) {
        sess.push_log(MsgRole::Error, "cmd", "Unknown command: " + cmd + " (type /help)");
    }
    return out;
}

} // namespace sai
