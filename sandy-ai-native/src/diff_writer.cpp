#include "diff_writer.hpp"

#include <algorithm>
#include <fstream>

namespace sai {
namespace {
std::string rstrip_nl(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
    return s;
}
} // namespace

std::vector<PendingEdit> prepare_edits(
    const fs::path& root,
    const std::string& reply,
    const std::vector<std::string>& fallback_targets,
    bool allow_raw_fallback,
    std::vector<std::string>& out_messages,
    int max_file_tokens)
{
    std::vector<PendingEdit> pending;
    auto ops = parse_edits(reply, fallback_targets, allow_raw_fallback);
    std::error_code ec;
    for (const auto& op : ops) {
        auto tgt = resolve_repo_path(root, op.rel_path, false);
        if (!tgt || fs::is_directory(*tgt, ec)) {
            out_messages.push_back("Blocked invalid/unsafe path: " + op.rel_path);
            continue;
        }
        std::string rel_norm = fs::relative(*tgt, root, ec).generic_string();
        bool existed = fs::is_regular_file(*tgt, ec);
        std::string old_text = existed ? read_file_text(*tgt) : "";
        std::string new_text;
        if (op.kind == EditOp::Kind::File) {
            new_text = op.content;
        } else {
            std::size_t pos = old_text.find(op.search);
            if (pos != std::string::npos) {
                new_text = old_text.substr(0, pos) + op.content + old_text.substr(pos + op.search.size());
            } else {
                std::string s_strip = rstrip_nl(op.search);
                std::size_t p2 = s_strip.empty() ? std::string::npos : old_text.find(s_strip);
                if (p2 != std::string::npos) {
                    new_text = old_text.substr(0, p2) + rstrip_nl(op.content) + old_text.substr(p2 + s_strip.size());
                } else {
                    out_messages.push_back("SEARCH block not found in " + rel_norm + " (skipped).");
                    continue;
                }
            }
        }
        if (new_text == old_text) { out_messages.push_back("No changes for " + rel_norm + "."); continue; }
        PendingEdit pe;
        pe.target = *tgt;
        pe.rel_norm = rel_norm;
        pe.kind_label = (op.kind == EditOp::Kind::File) ? "FILE" : "REPLACE";
        pe.old_text = std::move(old_text);
        pe.new_text = std::move(new_text);
        pe.existed = existed;
        pe.new_tokens = est_tokens(pe.new_text);
        pe.over_budget = (max_file_tokens > 0 && pe.new_tokens > max_file_tokens);
        pe.diff_lines = make_unified_diff(pe.old_text, pe.new_text, pe.rel_norm, 80);
        pending.push_back(std::move(pe));
    }
    return pending;
}

bool commit_pending_edit(
    const PendingEdit& pe,
    std::vector<std::string>& edit_files,
    std::vector<UndoEntry>& batch_out,
    std::string& err)
{
    std::error_code ec;
    if (pe.target.has_parent_path()) fs::create_directories(pe.target.parent_path(), ec);
    std::ofstream f(pe.target, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) { err = "Cannot write file: " + pe.rel_norm; return false; }
    f.write(pe.new_text.data(), static_cast<std::streamsize>(pe.new_text.size()));
    if (!f.good()) { err = "Disk write error: " + pe.rel_norm; return false; }
    batch_out.push_back({pe.target, pe.existed ? std::optional<std::string>(pe.old_text) : std::nullopt});
    if (std::find(edit_files.begin(), edit_files.end(), pe.rel_norm) == edit_files.end()) edit_files.push_back(pe.rel_norm);
    return true;
}

bool save_text_to_repo_file(
    const fs::path& root,
    const std::string& rel_arg,
    const std::string& raw_reply,
    std::vector<std::string>& edit_files,
    std::vector<std::vector<UndoEntry>>& undo_stack,
    std::string& out_msg)
{
    if (raw_reply.empty()) { out_msg = "No previous model reply to save."; return false; }
    std::error_code ec;
    auto tgt = resolve_repo_path(root, rel_arg, false);
    if (!tgt || fs::is_directory(*tgt, ec)) { out_msg = "Invalid target path: " + rel_arg; return false; }
    std::string rel_norm = fs::relative(*tgt, root, ec).generic_string();
    auto ops = parse_edits(raw_reply, {rel_norm}, true);
    std::string content = ops.empty() ? strip_outer_fence(raw_reply + "\n", rel_norm) : ops[0].content;
    bool existed = fs::is_regular_file(*tgt, ec);
    std::string old_text = existed ? read_file_text(*tgt) : "";
    if (tgt->has_parent_path()) fs::create_directories(tgt->parent_path(), ec);
    std::ofstream f(*tgt, std::ios::binary | std::ios::trunc);
    if (!f.is_open()) { out_msg = "Cannot write: " + rel_norm; return false; }
    f.write(content.data(), static_cast<std::streamsize>(content.size()));
    undo_stack.push_back({{*tgt, existed ? std::optional<std::string>(old_text) : std::nullopt}});
    if (std::find(edit_files.begin(), edit_files.end(), rel_norm) == edit_files.end()) edit_files.push_back(rel_norm);
    out_msg = "Saved last reply to " + rel_norm + " (~" + std::to_string(est_tokens(content)) + " tok). Use /undo to revert.";
    return true;
}

std::vector<std::string> undo_last_batch(const fs::path& root, std::vector<std::vector<UndoEntry>>& undo_stack) {
    if (undo_stack.empty()) return {"Nothing to undo."};
    auto batch = std::move(undo_stack.back());
    undo_stack.pop_back();
    std::vector<std::string> msgs;
    std::error_code ec;
    for (auto it = batch.rbegin(); it != batch.rend(); ++it) {
        std::string rel = fs::relative(it->path, root, ec).generic_string();
        if (!it->old_content.has_value()) {
            fs::remove(it->path, ec);
            msgs.push_back("Removed newly created " + rel + ".");
        } else {
            std::ofstream f(it->path, std::ios::binary | std::ios::trunc);
            f.write(it->old_content->data(), static_cast<std::streamsize>(it->old_content->size()));
            msgs.push_back("Restored " + rel + ".");
        }
    }
    return msgs;
}

} // namespace sai
