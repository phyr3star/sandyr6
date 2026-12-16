#include "session.hpp"
#include "parser.hpp"

#include <sstream>

namespace sai {

std::string Session::build_system_prompt() const {
    std::string out = kSystemBasePrompt;
    bool ok = false;
    if (!system_prompt_file.empty()) {
        if (auto sp = resolve_repo_path(root, system_prompt_file, true)) {
            std::string custom = read_file_text(*sp, &ok);
            if (ok && !custom.empty()) {
                out += "\n\n--- PROJECT SYSTEM INSTRUCTIONS (" + system_prompt_file + ") ---\n" + custom;
            }
        }
    }
    for (const auto& m : context_maps) {
        if (auto mp = resolve_repo_path(root, m, true)) {
            std::string txt = read_file_text(*mp, &ok);
            if (ok && !txt.empty()) {
                out += "\n\n--- PROJECT CONTEXT (" + m + ") ---\n" + txt;
            }
        }
    }
    return out;
}

std::string Session::build_files_block() const {
    std::ostringstream ss;
    auto emit = [&](const char* label, const std::vector<std::string>& files) {
        for (const auto& rel : files) {
            bool ok = false;
            std::string txt = read_file_text(root / rel, &ok);
            if (!ok) continue;
            std::string f = safe_fence(txt);
            if (ss.tellp() > 0) ss << "\n\n";
            ss << "### " << label << ": " << rel << "\n" << f << "\n" << txt << "\n" << f;
        }
    };
    emit("READ-ONLY", read_files);
    emit("EDITABLE", edit_files);
    return ss.str();
}

std::vector<ChatMessage> Session::build_messages(
    const std::string& user_prompt,
    bool ask_only,
    const std::vector<std::string>& target_hint) const
{
    std::vector<ChatMessage> msgs;
    msgs.push_back({"system", build_system_prompt()});
    std::string fblock = build_files_block();
    if (!fblock.empty()) {
        msgs.push_back({"user", "Current workspace files:\n\n" + fblock});
        msgs.push_back({"assistant", "Files loaded. Ready for your request."});
    }
    for (const auto& h : history) msgs.push_back(h);
    std::string p = user_prompt;
    if (ask_only) {
        p = "[QUESTION ONLY — do not emit edit blocks]\n" + user_prompt;
    } else if (!target_hint.empty()) {
        std::string list;
        for (std::size_t i = 0; i < target_hint.size(); ++i) {
            if (i > 0) list += ", ";
            list += target_hint[i];
        }
        p += "\n\n[Write directly into: " + list + " using <<<FILE " + target_hint[0] + ">>> ... <<<END>>>]";
    }
    msgs.push_back({"user", std::move(p)});
    return msgs;
}

ContextBreakdown Session::context_usage() const {
    ContextBreakdown cb;
    cb.sys_maps = est_tokens(build_system_prompt());
    cb.files = est_tokens(build_files_block());
    for (const auto& h : history) cb.history += est_tokens(h.content);
    cb.total = cb.sys_maps + cb.files + cb.history;
    return cb;
}

ChatRequestOpts Session::make_request_opts() const {
    ChatRequestOpts o;
    o.base_url = url;
    o.model = model;
    o.api_key = api_key;
    o.backend = resolved_backend;
    o.temperature = temp;
    o.max_tokens = max_tokens;
    o.timeout_s = timeout_s;
    o.stream = stream;
    o.use_dry = use_dry;
    o.return_progress = analytics;
    return o;
}

} // namespace sai
