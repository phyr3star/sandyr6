#include "tui_complete.hpp"

#include <algorithm>
#include <cctype>
#include <set>

namespace sai {
namespace {

std::string to_lo(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool skip_walk_dir(const std::string& name) {
    static const std::set<std::string> kSkip = {
        ".git", "node_modules", "target", "build", "build-host", "dist",
        ".venv", "venv", "__pycache__", ".gradle", ".cxx", ".kotlin",
        ".cache", ".idea", ".vscode", ".next"
    };
    return kSkip.count(name) > 0;
}

bool is_path_command(const std::string& cmd) {
    static const std::set<std::string> kPathCmds = {
        "/add", "/add!", "/read", "/drop", "/write", "/save", "/dump", "/map"
    };
    return kPathCmds.count(cmd) > 0;
}

int score_path_match(const std::string& path_lo, const std::string& fname_lo, const std::string& q_lo) {
    if (q_lo.empty()) return 10;
    if (fname_lo == q_lo || path_lo == q_lo) return 1000;
    if (fname_lo.rfind(q_lo, 0) == 0) return 850 - static_cast<int>(path_lo.size());
    if (path_lo.rfind(q_lo, 0) == 0) return 750 - static_cast<int>(path_lo.size());
    if (auto fpos = fname_lo.find(q_lo); fpos != std::string::npos) return 600 - static_cast<int>(fpos * 4 + path_lo.size());
    if (auto ppos = path_lo.find(q_lo); ppos != std::string::npos) return 450 - static_cast<int>(ppos * 2 + path_lo.size());
    std::size_t qi = 0;
    int bonus = 0;
    for (std::size_t i = 0; i < path_lo.size() && qi < q_lo.size(); ++i) {
        if (path_lo[i] == q_lo[qi]) {
            if (i == 0 || path_lo[i - 1] == '/' || path_lo[i - 1] == '_' || path_lo[i - 1] == '-') bonus += 8;
            ++qi;
        }
    }
    return (qi == q_lo.size()) ? (200 + bonus - static_cast<int>(path_lo.size())) : 0;
}

std::vector<CompletionItem> match_static_list(
    const std::vector<std::pair<const char*, const char*>>& entries,
    const std::string& prefix)
{
    std::string p_lo = to_lo(prefix);
    std::vector<CompletionItem> out;
    for (const auto& [k, d] : entries) {
        std::string ks(k);
        if (ks.rfind(p_lo, 0) == 0) out.push_back({ks, d, 100});
    }
    return out;
}

} // namespace

void VisualCompleter::close() {
    open_ = false;
    user_navigated_ = false;
    selected_ = 0;
    items_.clear();
}

void VisualCompleter::move(int delta) {
    if (!is_open()) return;
    int n = static_cast<int>(items_.size());
    selected_ = (selected_ + delta % n + n) % n;
    user_navigated_ = true;
}

void VisualCompleter::ensure_file_cache(const fs::path& root) {
    auto now = std::chrono::steady_clock::now();
    if (cache_ready_ && cached_root_ == root &&
        std::chrono::duration<double>(now - cache_ts_).count() < 10.0) {
        return;
    }
    cached_files_.clear();
    cached_root_ = root;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
         it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        const fs::path& p = it->path();
        if (it->is_directory(ec)) {
            if (skip_walk_dir(p.filename().string())) it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        std::string rel = fs::relative(p, root, ec).generic_string();
        auto fsz = it->file_size(ec);
        int tok = ec ? 0 : static_cast<int>(static_cast<double>(fsz) / kBytesPerToken);
        cached_files_.emplace_back(std::move(rel), tok);
    }
    std::sort(cached_files_.begin(), cached_files_.end());
    cache_ts_ = now;
    cache_ready_ = true;
}

std::vector<CompletionItem> VisualCompleter::match_files(const std::string& query) const {
    std::string q_lo = to_lo(query);
    std::vector<CompletionItem> out;
    for (const auto& [rel, tok] : cached_files_) {
        std::string p_lo = to_lo(rel);
        auto sl = p_lo.rfind('/');
        std::string f_lo = (sl == std::string::npos) ? p_lo : p_lo.substr(sl + 1);
        int sc = score_path_match(p_lo, f_lo, q_lo);
        if (sc > 0) out.push_back({rel, "~" + std::to_string(tok) + "t", sc});
    }
    std::sort(out.begin(), out.end(), [](const CompletionItem& a, const CompletionItem& b) {
        return (a.score != b.score) ? (a.score > b.score) : (a.text < b.text);
    });
    if (out.size() > 30) out.resize(30);
    return out;
}

std::vector<CompletionItem> VisualCompleter::match_named_list(
    const std::vector<std::string>& items, const std::string& meta, const std::string& query) const
{
    std::string q_lo = to_lo(query);
    std::vector<CompletionItem> out;
    for (const auto& item : items) {
        std::string p_lo = to_lo(item);
        auto sl = p_lo.rfind('/');
        std::string f_lo = (sl == std::string::npos) ? p_lo : p_lo.substr(sl + 1);
        int sc = score_path_match(p_lo, f_lo, q_lo);
        if (sc > 0) out.push_back({item, meta, sc});
    }
    std::sort(out.begin(), out.end(), [](const CompletionItem& a, const CompletionItem& b) {
        return (a.score != b.score) ? (a.score > b.score) : (a.text < b.text);
    });
    return out;
}

void VisualCompleter::update(
    const fs::path& root,
    const std::string& input_buf,
    std::size_t cursor_pos,
    bool force_open,
    const CompletionContext& ctx)
{
    if (cursor_pos > input_buf.size()) cursor_pos = input_buf.size();
    std::size_t start = cursor_pos;
    while (start > 0 && input_buf[start - 1] != ' ' && input_buf[start - 1] != '\t' && input_buf[start - 1] != '\n') --start;
    std::string tok = input_buf.substr(start, cursor_pos - start);

    auto sp0 = input_buf.find_first_of(" \t\n");
    std::string first_lo = to_lo((sp0 == std::string::npos) ? input_buf : input_buf.substr(0, sp0));

    bool want_cmd = (start == 0 && !tok.empty() && tok[0] == '/');
    bool in_path_cmd = (start > 0 && is_path_command(first_lo));
    bool in_arg_cmd = (start > 0 && (first_lo == "/profile" || first_lo == "/model" || first_lo == "/backend"));
    bool looks_path_tok = (tok.find('/') != std::string::npos || (tok.size() >= 2 && tok.find('.') != std::string::npos));

    if (!want_cmd && !in_path_cmd && !in_arg_cmd && !looks_path_tok && !force_open) {
        close();
        return;
    }

    tok_start_ = start;
    tok_end_ = cursor_pos;
    is_cmd_mode_ = want_cmd;
    if (want_cmd) {
        items_ = match_commands(tok);
    } else if (first_lo == "/backend" && start > 0) {
        static const std::vector<std::pair<const char*, const char*>> kBackends = {
            {"auto", "Auto-detect llama.cpp vs OpenAI"},
            {"llamacpp", "llama.cpp DRY + progress + /slots"},
            {"openai", "Strict standard OpenAI API"}
        };
        items_ = match_static_list(kBackends, tok);
    } else if (first_lo == "/profile" && start > 0) {
        items_ = match_named_list(ctx.profiles, "profile", tok);
    } else if (first_lo == "/model" && start > 0) {
        items_ = match_named_list(ctx.models, "model", tok);
    } else if (first_lo == "/drop" && start > 0 && !ctx.loaded_files.empty()) {
        items_ = match_named_list(ctx.loaded_files, "loaded", tok);
    } else {
        ensure_file_cache(root);
        items_ = match_files(tok);
        if (first_lo == "/map" && start > 0 && (tok.empty() || std::string("none").rfind(to_lo(tok), 0) == 0)) {
            items_.insert(items_.begin(), {"none", "Clear context maps", 900});
        }
    }

    if (!force_open && items_.size() == 1 && items_[0].text == tok) { close(); return; }
    if (items_.empty()) { close(); return; }
    open_ = true;
    if (selected_ >= static_cast<int>(items_.size())) selected_ = 0;
    user_navigated_ = false;
}

bool VisualCompleter::accept(std::string& input_buf, std::size_t& cursor_pos) {
    if (!is_open()) return false;
    const std::string& pick = items_[static_cast<std::size_t>(selected_)].text;
    std::string ins = pick + (is_cmd_mode_ ? " " : "");
    if (tok_start_ <= tok_end_ && tok_end_ <= input_buf.size()) {
        input_buf.replace(tok_start_, tok_end_ - tok_start_, ins);
        cursor_pos = tok_start_ + ins.size();
    }
    close();
    return true;
}

} // namespace sai
