#pragma once
// Aider-like live visual filepath, profile, model & slash-command autocomplete popup
#include "paths.hpp"

#include <chrono>
#include <string>
#include <vector>

namespace sai {

struct CompletionItem {
    std::string text;      // value to insert (path, /command, profile, or model)
    std::string meta;      // right-aligned hint (e.g. "~1420t" or command summary)
    int score = 0;
};

struct CompletionContext {
    std::vector<std::string> loaded_files;
    std::vector<std::string> profiles;
    std::vector<std::string> models;
};

class VisualCompleter {
public:
    void invalidate_cache() { cache_ready_ = false; }

    // Recompute candidate list for the token at cursor_pos inside input_buf.
    void update(const fs::path& root,
                const std::string& input_buf,
                std::size_t cursor_pos,
                bool force_open = false,
                const CompletionContext& ctx = {});

    void close();
    void move(int delta);
    bool accept(std::string& input_buf, std::size_t& cursor_pos);

    bool is_open() const { return open_ && !items_.empty(); }
    bool user_navigated() const { return user_navigated_; }
    bool is_cmd_mode() const { return is_cmd_mode_; }
    int selected_index() const { return selected_; }
    const std::vector<CompletionItem>& items() const { return items_; }

    // Render bordered popup lines (exact visible width = popup_w, up to max_visible rows + 2 borders)
    std::vector<std::string> render_popup_lines(int popup_w, int max_visible = 7) const;

private:
    void ensure_file_cache(const fs::path& root);
    std::vector<CompletionItem> match_commands(const std::string& prefix) const;
    std::vector<CompletionItem> match_files(const std::string& query) const;
    std::vector<CompletionItem> match_named_list(const std::vector<std::string>& items,
                                                 const std::string& meta,
                                                 const std::string& query) const;

    bool open_ = false;
    bool user_navigated_ = false;
    bool is_cmd_mode_ = false;
    int selected_ = 0;
    std::size_t tok_start_ = 0;
    std::size_t tok_end_ = 0;
    std::vector<CompletionItem> items_;

    // Cached repo file index (refreshed every 10s or on invalidate_cache)
    bool cache_ready_ = false;
    std::chrono::steady_clock::time_point cache_ts_{};
    fs::path cached_root_;
    std::vector<std::pair<std::string, int>> cached_files_;
};

} // namespace sai
