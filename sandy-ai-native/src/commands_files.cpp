#include "commands.hpp"
#include "session_dump.hpp"

#include <algorithm>
#include <sstream>

namespace sai {
namespace {
std::vector<std::string> split_ws(const std::string& s) {
    std::vector<std::string> out;
    std::istringstream ss(s);
    std::string tok;
    while (ss >> tok) out.push_back(tok);
    return out;
}
} // namespace

bool execute_file_slash_command(Session& sess, const std::string& cmd, const std::string& arg, SlashOutcome& out) {
    if (cmd == "/files") {
        auto cb = sess.context_usage();
        int pct = (sess.ctx > 0) ? (100 * cb.total / sess.ctx) : 0;
        std::ostringstream ss;
        ss << "Workspace: " << sess.root.string() << "\n"
           << "Profile:   " << sess.profile_name << " (" << sess.url << ") | model=" << (sess.model.empty() ? "(auto)" : sess.model)
           << " | backend=" << backend_mode_name(sess.resolved_backend) << "\n"
           << "Maps:      ";
        if (sess.context_maps.empty()) ss << "(none)\n";
        else { for (std::size_t i = 0; i < sess.context_maps.size(); ++i) ss << (i ? ", " : "") << sess.context_maps[i]; ss << "\n"; }
        ss << "Budget:    " << cb.total << "/" << sess.ctx << " tok (" << pct << "%) [sys=" << cb.sys_maps
           << ", files=" << cb.files << ", hist=" << cb.history << "]";
        sess.push_log(MsgRole::System, "files", ss.str());
        return true;
    }
    if (cmd == "/stats") {
        auto cb = sess.context_usage();
        auto lines = sess.stats.format_dashboard(cb.total, sess.ctx, sess.short_label(), sess.model);
        std::ostringstream ss;
        for (std::size_t i = 0; i < lines.size(); ++i) { if (i) ss << "\n"; ss << lines[i]; }
        sess.push_log(MsgRole::System, "stats", ss.str());
        return true;
    }
    if (cmd == "/health") {
        std::ostringstream ss;
        auto cur = probe_server_info(sess.url, sess.api_key, sess.model, true);
        ss << "  active (" << sess.url << "): " << (cur.ok ? ("OK (model=" + cur.primary_model + ", " +
            std::to_string(cur.models.size()) + " models, backend=" + (cur.is_llamacpp ? "llamacpp" : "openai") + ")") : ("DOWN (" + cur.error + ")")) << "\n";
        for (const auto& [k, p] : sess.config.profiles) {
            if (p.url == sess.url) continue;
            auto pr = probe_server_info(p.url, p.api_key, p.model, false);
            ss << "  [" << k << "] (" << p.url << "): " << (pr.ok ? ("OK (" + pr.primary_model + ")") : ("DOWN (" + pr.error + ")")) << "\n";
        }
        sess.push_log(MsgRole::System, "health", ss.str());
        return true;
    }
    if (cmd == "/map") {
        if (arg.empty() || arg == "none" || arg == "off" || arg == "clear") {
            sess.context_maps.clear();
            sess.push_log(MsgRole::Info, "map", "Cleared loaded context maps.");
        } else {
            sess.push_log(MsgRole::Info, "map", sess.add_context_map(arg));
        }
        return true;
    }
    if (cmd == "/add" || cmd == "/add!") {
        bool create = (cmd == "/add!");
        for (const auto& tok : split_ws(arg)) sess.push_log(MsgRole::Info, "add", sess.add_file_path(tok, false, create));
        return true;
    }
    if (cmd == "/read") {
        for (const auto& tok : split_ws(arg)) sess.push_log(MsgRole::Info, "read", sess.add_file_path(tok, true, false));
        return true;
    }
    if (cmd == "/drop") {
        for (const auto& tok : split_ws(arg)) {
            sess.edit_files.erase(std::remove(sess.edit_files.begin(), sess.edit_files.end(), tok), sess.edit_files.end());
            sess.read_files.erase(std::remove(sess.read_files.begin(), sess.read_files.end(), tok), sess.read_files.end());
        }
        sess.push_log(MsgRole::Info, "drop", "Dropped: " + arg);
        return true;
    }
    if (cmd == "/find") {
        auto m = search_repo_files(sess.root, arg);
        if (m.empty()) sess.push_log(MsgRole::Info, "find", "No matches for '" + arg + "'.");
        else {
            std::ostringstream ss;
            for (std::size_t i = 0; i < std::min<std::size_t>(20, m.size()); ++i) ss << "  " << m[i] << "\n";
            if (m.size() > 20) ss << "  ... (" << (m.size() - 20) << " more)";
            sess.push_log(MsgRole::System, "find", ss.str());
        }
        return true;
    }
    if (cmd == "/undo") {
        auto msgs = undo_last_batch(sess.root, sess.undo_stack);
        std::ostringstream ss;
        for (std::size_t i = 0; i < msgs.size(); ++i) { if (i) ss << "\n"; ss << msgs[i]; }
        sess.push_log(MsgRole::Info, "undo", ss.str());
        return true;
    }
    if (cmd == "/save") {
        if (arg.empty()) sess.push_log(MsgRole::Error, "save", "Usage: /save <relative/path>");
        else {
            std::string msg;
            bool ok = save_text_to_repo_file(sess.root, arg, sess.last_reply, sess.edit_files, sess.undo_stack, msg);
            sess.push_log(ok ? MsgRole::Info : MsgRole::Error, "save", msg);
        }
        return true;
    }
    if (cmd == "/dump") {
        std::string msg;
        bool ok = dump_session_to_txt(sess, arg, msg);
        sess.push_log(ok ? MsgRole::Info : MsgRole::Error, "dump", msg);
        return true;
    }
    if (cmd == "/write") {
        std::size_t wsp = arg.find_first_of(" \t");
        if (wsp == std::string::npos) { sess.push_log(MsgRole::Error, "write", "Usage: /write <relative/path> <instruction>"); return true; }
        std::string p_arg = arg.substr(0, wsp), instr = arg.substr(wsp + 1);
        while (!instr.empty() && (instr.front() == ' ' || instr.front() == '\t')) instr.erase(instr.begin());
        auto tgt = resolve_repo_path(sess.root, p_arg, false);
        std::error_code ec;
        if (!tgt || fs::is_directory(*tgt, ec)) { sess.push_log(MsgRole::Error, "write", "Invalid target path: " + p_arg); return true; }
        std::string rel = fs::relative(*tgt, sess.root, ec).generic_string();
        if (fs::is_regular_file(*tgt, ec) && std::find(sess.edit_files.begin(), sess.edit_files.end(), rel) == sess.edit_files.end()) sess.edit_files.push_back(rel);
        out.action = SlashOutcome::Action::SendPrompt;
        out.prompt = instr; out.force_write = true; out.explicit_targets = {rel};
        return true;
    }
    if (cmd == "/ask") {
        if (arg.empty()) { sess.push_log(MsgRole::Error, "ask", "Usage: /ask <question>"); return true; }
        out.action = SlashOutcome::Action::SendPrompt; out.prompt = arg; out.ask_only = true;
        return true;
    }
    if (cmd == "/check") {
        if (!arg.empty()) sess.check_cmd = arg;
        if (sess.check_cmd.empty()) {
            sess.push_log(MsgRole::Info, "check", "No check command configured. Run `/check <cmd>` or set `check_cmd` in .sandy-ai.conf.");
            return true;
        }
        int rc = 0;
        std::string res = run_shell_capture(sess.root, sess.check_cmd, rc);
        sess.last_cmd_output = (res.size() > 3000) ? res.substr(res.size() - 3000) : res;
        sess.push_log(rc == 0 ? MsgRole::Info : MsgRole::Error, "check [exit " + std::to_string(rc) + "]", res);
        return true;
    }
    if (cmd == "/run") {
        if (arg.empty()) { sess.push_log(MsgRole::Error, "run", "Usage: /run <shell command>"); return true; }
        int rc = 0;
        std::string res = run_shell_capture(sess.root, arg, rc);
        sess.last_cmd_output = (res.size() > 3000) ? res.substr(res.size() - 3000) : res;
        sess.push_log(rc == 0 ? MsgRole::System : MsgRole::Error, "run [exit " + std::to_string(rc) + "]",
                      (res.size() > 4000) ? res.substr(res.size() - 4000) : res);
        return true;
    }
    if (cmd == "/fix") {
        if (sess.last_cmd_output.empty()) { sess.push_log(MsgRole::Error, "fix", "No previous /run or /check output captured yet."); return true; }
        out.action = SlashOutcome::Action::SendPrompt;
        out.prompt = (arg.empty() ? "Fix the errors from this command output:" : arg) + "\n\n```\n" + sess.last_cmd_output + "\n```";
        return true;
    }
    return false;
}

} // namespace sai
