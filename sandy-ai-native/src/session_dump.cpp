#include "session_dump.hpp"

#include <ctime>
#include <fstream>
#include <sstream>

namespace sai {
namespace {

std::string timestamp_now(const char* fmt) {
    std::time_t t = std::time(nullptr);
    std::tm tm_buf{};
    ::localtime_r(&t, &tm_buf);
    char buf[64];
    std::strftime(buf, sizeof(buf), fmt, &tm_buf);
    return buf;
}

const char* role_name(MsgRole r) {
    switch (r) {
        case MsgRole::User: return "USER";
        case MsgRole::Assistant: return "ASSISTANT";
        case MsgRole::Think: return "THINK";
        case MsgRole::System: return "SYSTEM";
        case MsgRole::Diff: return "DIFF";
        case MsgRole::Error: return "ERROR";
        case MsgRole::Info: return "INFO";
    }
    return "INFO";
}

} // namespace

bool dump_session_to_txt(const Session& sess, const std::string& path_arg, std::string& out_msg) {
    std::string raw_target = path_arg;
    if (raw_target.empty()) {
        raw_target = ".sandy-ai/session-" + timestamp_now("%Y%m%d-%H%M%S") + ".txt";
    } else if (raw_target.find('.') == std::string::npos) {
        raw_target += ".txt";
    }

    std::error_code ec;
    auto target = resolve_repo_path(sess.root, raw_target, false);
    if (!target || fs::is_directory(*target, ec)) {
        out_msg = "Invalid or unsafe dump path: " + raw_target;
        return false;
    }

    if (target->has_parent_path()) fs::create_directories(target->parent_path(), ec);
    std::ofstream f(*target, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) {
        out_msg = "Cannot open dump file for writing: " + target->string();
        return false;
    }

    auto cb = sess.context_usage();
    auto snap = sess.speed.snapshot(true);
    int ctx_pct = (sess.ctx > 0) ? (100 * cb.total / sess.ctx) : 0;

    std::ostringstream ss;
    ss << "================================================================================\n"
       << "SANDY-AI — FULL SESSION DUMP\n"
       << "================================================================================\n"
       << "Timestamp:     " << timestamp_now("%Y-%m-%d %H:%M:%S %Z") << "\n"
       << "Workspace:     " << sess.root.string() << "\n"
       << "Profile:       " << sess.profile_name << " (" << sess.url << ")\n"
       << "Model ID:      " << (sess.model.empty() ? "(auto)" : sess.model) << "\n"
       << "Backend:       " << backend_mode_name(sess.resolved_backend)
       << " (pref=" << backend_mode_name(sess.backend_pref) << ")\n"
       << "Context Limit: " << sess.ctx << " tok (current est: " << cb.total << " tok / " << ctx_pct << "%)\n"
       << "  Breakdown:   sys+maps=" << cb.sys_maps << " tok | files=" << cb.files << " tok | history=" << cb.history << " tok\n"
       << "Settings:      temp=" << sess.temp << " max_tokens=" << sess.max_tokens
       << " max_think=" << sess.max_think << " timeout=" << sess.timeout_s << "s\n"
       << "Flags:         stream=" << (sess.stream ? "ON" : "OFF")
       << " auto_write=" << (sess.auto_write ? "ON" : "OFF")
       << " dry=" << (sess.use_dry ? "ON" : "OFF")
       << " loop_guard=" << (sess.loop_guard ? "ON" : "OFF")
       << " analytics=" << (sess.analytics ? "ON" : "OFF") << "\n\n";

    ss << "--------------------------------------------------------------------------------\n"
       << "CONTEXT MAPS & LOADED FILES\n"
       << "--------------------------------------------------------------------------------\n"
       << "Context Maps (" << sess.context_maps.size() << "):\n";
    for (const auto& m : sess.context_maps) {
        std::string txt = read_file_text(sess.root / m);
        ss << "  [M] " << m << " (~" << est_tokens(txt) << " tok, " << txt.size() << " B)\n";
    }
    ss << "Editable Files (" << sess.edit_files.size() << "):\n";
    for (const auto& rel : sess.edit_files) {
        std::string txt = read_file_text(sess.root / rel);
        ss << "  [E] " << rel << " (~" << est_tokens(txt) << " tok, " << txt.size() << " B)\n";
    }
    ss << "Read-Only Files (" << sess.read_files.size() << "):\n";
    for (const auto& rel : sess.read_files) {
        std::string txt = read_file_text(sess.root / rel);
        ss << "  [R] " << rel << " (~" << est_tokens(txt) << " tok, " << txt.size() << " B)\n";
    }
    ss << "Undo Stack:    " << sess.undo_stack.size() << " batch(es) available\n\n";

    ss << "--------------------------------------------------------------------------------\n"
       << "SESSION ANALYTICS\n"
       << "--------------------------------------------------------------------------------\n";
    for (const auto& ln : sess.stats.format_dashboard(cb.total, sess.ctx, sess.short_label(), sess.model)) {
        ss << "  " << ln << "\n";
    }
    if (snap.pp_total > 0) {
        ss << "  Last Prefill Progress: " << snap.pp_processed << "/" << snap.pp_total
           << " (cache=" << snap.pp_cache << ", avg=" << snap.pp_avg_tps << " t/s)\n";
    }
    ss << "\n";

    std::vector<TranscriptEntry> tsnap;
    {
        std::lock_guard<std::mutex> lk(sess.transcript_mtx);
        tsnap = sess.transcript;
    }
    ss << "--------------------------------------------------------------------------------\n"
       << "FULL TRANSCRIPT (" << tsnap.size() << " entries)\n"
       << "--------------------------------------------------------------------------------\n";
    for (std::size_t i = 0; i < tsnap.size(); ++i) {
        ss << "\n[" << (i + 1) << "] [" << role_name(tsnap[i].role) << ":" << tsnap[i].header << "]\n"
           << tsnap[i].text;
        if (tsnap[i].text.empty() || tsnap[i].text.back() != '\n') ss << "\n";
    }

    ss << "\n--------------------------------------------------------------------------------\n"
       << "RAW MODEL CHAT HISTORY (" << sess.history.size() << " messages)\n"
       << "--------------------------------------------------------------------------------\n";
    for (std::size_t i = 0; i < sess.history.size(); ++i) {
        ss << "\n--- history[" << i << "] role=" << sess.history[i].role << " ---\n"
           << sess.history[i].content;
        if (sess.history[i].content.empty() || sess.history[i].content.back() != '\n') ss << "\n";
    }

    if (!sess.last_cmd_output.empty()) {
        ss << "\n--------------------------------------------------------------------------------\n"
           << "LAST /run OR /check OUTPUT\n"
           << "--------------------------------------------------------------------------------\n"
           << sess.last_cmd_output;
        if (sess.last_cmd_output.back() != '\n') ss << "\n";
    }

    std::string payload = ss.str();
    f.write(payload.data(), static_cast<std::streamsize>(payload.size()));
    if (!f.good()) {
        out_msg = "Write error while dumping session to " + target->string();
        return false;
    }
    std::string rel = fs::relative(*target, sess.root, ec).generic_string();
    out_msg = "Dumped full session (" + std::to_string(tsnap.size()) + " transcript entries, " +
              std::to_string(payload.size()) + " B) to " + rel;
    return true;
}

} // namespace sai
