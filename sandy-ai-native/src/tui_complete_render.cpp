#include "tui_complete.hpp"

#include <algorithm>
#include <cctype>
#include <string>

namespace sai {
namespace {

constexpr const char* kReset = "\033[0m";
constexpr const char* kBold = "\033[1m";
constexpr const char* kDim = "\033[2m";
constexpr const char* kCyan = "\033[36m";
constexpr const char* kBgPop = "\033[48;5;236m\033[97m";
constexpr const char* kBgSel = "\033[48;5;31m\033[97m";

std::string fit_ascii_or_utf8(const std::string& s, int width) {
    if (width <= 0) return {};
    std::string out;
    out.reserve(static_cast<std::size_t>(width) + 8);
    int vis = 0;
    std::size_t i = 0;
    while (i < s.size() && vis < width) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        std::size_t len = 1;
        if ((c & 0xE0u) == 0xC0u) len = 2;
        else if ((c & 0xF0u) == 0xE0u) len = 3;
        else if ((c & 0xF8u) == 0xF0u) len = 4;
        if (i + len > s.size()) len = 1;
        out.append(s, i, len);
        i += len;
        ++vis;
    }
    if (vis < width) out.append(static_cast<std::size_t>(width - vis), ' ');
    return out;
}

std::string trim_left_ellipsis(const std::string& s, int width) {
    if (width <= 0) return {};
    if (static_cast<int>(s.size()) <= width) return fit_ascii_or_utf8(s, width);
    if (width <= 3) return fit_ascii_or_utf8(s, width);
    return "..." + s.substr(s.size() - static_cast<std::size_t>(width - 3));
}

} // namespace

std::vector<CompletionItem> VisualCompleter::match_commands(const std::string& prefix) const {
    static const std::vector<std::pair<const char*, const char*>> kCmdDesc = {
        {"/add", "Add editable file"}, {"/add!", "Create & add new file"},
        {"/analytics", "Toggle live prefill/RAM"}, {"/ask", "Ask without edits"},
        {"/auto", "Toggle auto-write"}, {"/backend", "Protocol auto|llamacpp|openai"},
        {"/check", "Run configured check cmd"}, {"/clear", "Clear chat history"},
        {"/ctx", "Set context token budget"}, {"/drop", "Drop file from session"},
        {"/dump", "Dump full session to .txt"}, {"/files", "Show context budget"},
        {"/find", "Search workspace files"}, {"/fix", "Fix last /run or /check errors"},
        {"/guard", "Toggle DRY/loop guard"}, {"/health", "Probe endpoint & profiles"},
        {"/help", "Show commands"}, {"/map", "Load repo context map"},
        {"/model", "List or switch model ID"}, {"/profile", "List or switch INI profile"},
        {"/quit", "Exit cleanly"}, {"/read", "Add read-only file"},
        {"/run", "Run shell command"}, {"/save", "Save last reply to file"},
        {"/sidebar", "Toggle sidebar (F2)"}, {"/stats", "Session analytics"},
        {"/stream", "Toggle SSE streaming"}, {"/undo", "Revert last file write"},
        {"/url", "Switch API base URL"}, {"/write", "Prompt & write to file"},
    };
    std::string p_lo = prefix;
    for (char& c : p_lo) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::vector<CompletionItem> out;
    for (const auto& [c, d] : kCmdDesc) {
        std::string cs(c);
        if (cs.rfind(p_lo, 0) == 0) out.push_back({cs, d, 100});
    }
    return out;
}

std::vector<std::string> VisualCompleter::render_popup_lines(int popup_w, int max_visible) const {
    if (!is_open() || popup_w < 24) return {};
    int total = static_cast<int>(items_.size());
    int vis_n = std::min(total, std::max(1, max_visible));
    int win_start = 0;
    if (selected_ >= vis_n) win_start = selected_ - vis_n + 1;

    std::vector<std::string> out;
    int inner_w = popup_w - 2;

    std::string title = is_cmd_mode_ ? " Commands " : " Filepath Autocomplete ";
    std::string hint = "(Tab accept | Up/Dn pick | Esc close) " +
                       std::to_string(selected_ + 1) + "/" + std::to_string(total) + " ";
    std::string top = "+" + title;
    if (static_cast<int>(top.size() + hint.size()) <= popup_w - 1) top += hint;
    else top += std::to_string(selected_ + 1) + "/" + std::to_string(total) + " ";
    if (static_cast<int>(top.size()) < popup_w - 1) {
        top.append(static_cast<std::size_t>(popup_w - 1 - top.size()), '-');
    }
    top = fit_ascii_or_utf8(top, popup_w - 1) + "+";
    out.push_back(std::string(kBgPop) + kCyan + top + kReset);

    for (int k = 0; k < vis_n; ++k) {
        int idx = win_start + k;
        const auto& it = items_[static_cast<std::size_t>(idx)];
        bool sel = (idx == selected_);
        std::string pfx = sel ? " > " : "   ";
        std::string meta = it.meta.empty() ? "" : (" " + it.meta + " ");
        if (static_cast<int>(meta.size()) > inner_w / 2) meta.clear();
        int name_w = std::max(6, inner_w - static_cast<int>(pfx.size() + meta.size()));
        std::string name_part = is_cmd_mode_ ? fit_ascii_or_utf8(it.text, name_w)
                                             : trim_left_ellipsis(it.text, name_w);
        std::string row = fit_ascii_or_utf8(pfx + name_part + meta, inner_w);
        char rbar = '|';
        if (k == 0 && win_start > 0) rbar = '^';
        else if (k == vis_n - 1 && win_start + vis_n < total) rbar = 'v';
        out.push_back(std::string(sel ? kBgSel : kBgPop) + (sel ? kBold : "") + "|" + row + rbar + kReset);
    }

    std::string bot = "+" + std::string(static_cast<std::size_t>(inner_w), '-') + "+";
    out.push_back(std::string(kBgPop) + kDim + bot + kReset);
    return out;
}

} // namespace sai
