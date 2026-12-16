#pragma once
// Compact unified diff generator, undoable file writer & /save handler
#include "parser.hpp"
#include "paths.hpp"

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sai {

struct UndoEntry {
    fs::path path;
    std::optional<std::string> old_content; // nullopt => newly created file (unlink on undo)
};

struct PendingEdit {
    fs::path target;
    std::string rel_norm;
    std::string kind_label;
    std::string old_text;
    std::string new_text;
    bool existed = false;
    int new_tokens = 0;
    bool over_budget = false;
    std::vector<std::string> diff_lines;
};

std::vector<std::string> make_unified_diff(const std::string& old_text, const std::string& new_text, const std::string& rel, int max_lines = 100);

std::vector<PendingEdit> prepare_edits(
    const fs::path& root,
    const std::string& reply,
    const std::vector<std::string>& fallback_targets,
    bool allow_raw_fallback,
    std::vector<std::string>& out_messages,
    int max_file_tokens = 0);

bool commit_pending_edit(
    const PendingEdit& pe,
    std::vector<std::string>& edit_files,
    std::vector<UndoEntry>& batch_out,
    std::string& err);

bool save_text_to_repo_file(
    const fs::path& root,
    const std::string& rel_arg,
    const std::string& raw_reply,
    std::vector<std::string>& edit_files,
    std::vector<std::vector<UndoEntry>>& undo_stack,
    std::string& out_msg);

std::vector<std::string> undo_last_batch(
    const fs::path& root,
    std::vector<std::vector<UndoEntry>>& undo_stack);

} // namespace sai
