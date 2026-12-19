#include "tui.hpp"

#include <algorithm>
#include <cstdio>
#include <unistd.h>

namespace sai {
namespace {

constexpr const char* kReset = "\033[0m";
constexpr const char* kDim = "\033[2m";
constexpr const char* kYellow = "\033[33m";
constexpr const char* kBgHeader = "\033[48;5;24m\033[97m";
constexpr const char* kBgBar = "\033[48;5;236m\033[97m";
constexpr const char* kBgInput = "\033[48;5;235m\033[97m";

void write_frame_stdout(const std::string& frame) {
    const char* p = frame.data();
    std::size_t rem = frame.size();
    while (rem > 0) {
        ssize_t w = ::write(STDOUT_FILENO, p, rem);
        if (w <= 0) break;
        p += w;
        rem -= static_cast<std::size_t>(w);
    }
}

} // namespace

void NativeTui::render(const Session& sess, bool busy, const std::string& confirm_prompt) {
    if (!raw_active_) return;
    LiveSnapshot snap = sess.speed.snapshot(sess.analytics);
    auto cb = sess.context_usage();
    int ctx_pct = (sess.ctx > 0) ? (100 * cb.total / sess.ctx) : 0;

    bool sidebar_on = show_sidebar && cols >= 92;
    int side_w = sidebar_on ? std::min(36, cols / 3) : 0;
    int left_w = sidebar_on ? (cols - side_w - 1) : cols;

    int input_lines = 1;
    for (char c : input_buf) if (c == '\n') ++input_lines;
    input_lines = std::clamp(input_lines, 1, 4);
    if (!confirm_prompt.empty()) input_lines = 1;

    int body_h = std::max(4, rows - 3 - input_lines);
    last_view_height = body_h;

    auto t_lines = build_transcript_lines(sess, left_w - 1);
    last_total_lines = static_cast<int>(t_lines.size());
    int max_scroll = std::max(0, last_total_lines - body_h);
    if (scroll_from_bottom > max_scroll) scroll_from_bottom = max_scroll;
    int start_idx = std::max(0, last_total_lines - body_h - scroll_from_bottom);
    auto s_lines = sidebar_on ? build_sidebar_lines(sess, snap, side_w, body_h) : std::vector<std::string>{};

    int popup_w = std::min(left_w - 2, 76);
    std::vector<std::string> pop_lines;
    if (!busy && confirm_prompt.empty() && completer.is_open() && popup_w >= 24 && body_h >= 4) {
        pop_lines = completer.render_popup_lines(popup_w, std::min(7, std::max(1, body_h - 3)));
    }
    int pop_h = static_cast<int>(pop_lines.size());
    int pop_start = body_h - pop_h;

    std::string frame;
    frame.reserve(static_cast<std::size_t>(rows * cols * 2));
    frame += "\033[?25l\033[H";

    char hbuf[256];
    std::string ram_s;
    if (sess.analytics && snap.mem.valid) {
        char r[48];
        std::snprintf(r, sizeof(r), " | RAM %.1f/%.1fG", snap.mem.used_gb, snap.mem.total_gb);
        ram_s = r;
    }
    std::string lbl = sess.short_label();
    std::string mdl = sess.model.empty() ? "(auto)" : sess.model;
    std::snprintf(hbuf, sizeof(hbuf), " sandy-ai [%s:%dk] %s (%s) | ctx %d/%d (%d%%)%s%s ",
                  lbl.c_str(), sess.ctx / 1024, mdl.c_str(),
                  backend_mode_name(sess.resolved_backend).c_str(),
                  cb.total, sess.ctx, ctx_pct, ram_s.c_str(),
                  scroll_from_bottom > 0 ? " [SCROLLED]" : "");
    frame += kBgHeader;
    frame += pad_or_trim_plain(hbuf, cols);
    frame += kReset;
    frame += "\r\n";

    for (int r = 0; r < body_h; ++r) {
        if (pop_h > 0 && r >= pop_start) {
            frame += " ";
            frame += pop_lines[static_cast<std::size_t>(r - pop_start)];
            int pad = left_w - 1 - popup_w;
            if (pad > 0) frame.append(static_cast<std::size_t>(pad), ' ');
        } else {
            int idx = start_idx + r;
            if (idx >= 0 && idx < last_total_lines) {
                frame += t_lines[static_cast<std::size_t>(idx)].ansi_text;
                int pad = left_w - t_lines[static_cast<std::size_t>(idx)].vis_len;
                if (pad > 0) frame.append(static_cast<std::size_t>(pad), ' ');
            } else {
                frame.append(static_cast<std::size_t>(left_w), ' ');
            }
        }
        if (sidebar_on) {
            frame += kDim;
            frame += "|";
            frame += kReset;
            if (r < static_cast<int>(s_lines.size())) frame += s_lines[static_cast<std::size_t>(r)];
            else frame.append(static_cast<std::size_t>(side_w), ' ');
        }
        frame += "\033[K\r\n";
    }

    std::string div_title = !confirm_prompt.empty()
        ? " CONFIRM EDIT "
        : (busy ? " STREAMING (Ctrl+C cancel | PgUp/PgDn scroll | F2 sidebar) "
                : " INPUT (Enter send | Alt+Enter newline | Tab complete | F2 sidebar) ");
    std::string div = "--" + div_title;
    if (static_cast<int>(div.size()) < cols) div.append(static_cast<std::size_t>(cols - div.size()), '-');
    frame += kDim;
    frame += pad_or_trim_plain(div, cols);
    frame += kReset;
    frame += "\r\n";

    int cur_row = 2 + body_h + 1;
    int cur_col = 1;
    if (!confirm_prompt.empty()) {
        frame += kBgInput;
        frame += kYellow;
        frame += pad_or_trim_plain(" " + confirm_prompt, cols);
        frame += kReset;
        frame += "\r\n";
        cur_col = std::min(cols, static_cast<int>(confirm_prompt.size()) + 2);
    } else {
        std::string ptag = "[" + sess.short_label() + ":" + std::to_string(sess.ctx / 1024) + "k" + (sess.auto_write ? "*" : "") + "]> ";
        std::vector<std::string> ilines;
        std::size_t p = 0;
        int cursor_line = 0, cursor_in_line = 0;
        while (true) {
            std::size_t nl = input_buf.find('\n', p);
            std::size_t end = (nl == std::string::npos) ? input_buf.size() : nl;
            if (cursor_pos >= p && cursor_pos <= end) {
                cursor_line = static_cast<int>(ilines.size());
                cursor_in_line = static_cast<int>(cursor_pos - p);
            }
            ilines.push_back(input_buf.substr(p, end - p));
            if (nl == std::string::npos) break;
            p = nl + 1;
        }
        int start_il = std::max(0, static_cast<int>(ilines.size()) - input_lines);
        for (int k = 0; k < input_lines; ++k) {
            int li = start_il + k;
            std::string pfx = (li == 0) ? ptag : std::string(ptag.size(), ' ');
            std::string txt = (li < static_cast<int>(ilines.size())) ? ilines[static_cast<std::size_t>(li)] : "";
            int avail = std::max(4, cols - static_cast<int>(pfx.size()));
            int hscroll = (li == cursor_line && cursor_in_line >= avail) ? (cursor_in_line - avail + 1) : 0;
            std::string vis = (hscroll < static_cast<int>(txt.size())) ? txt.substr(static_cast<std::size_t>(hscroll)) : "";
            frame += kBgInput;
            frame += pfx;
            frame += pad_or_trim_plain(vis, avail);
            frame += kReset;
            frame += "\r\n";
            if (li == cursor_line) {
                cur_row = 2 + body_h + 1 + k;
                cur_col = std::clamp(static_cast<int>(pfx.size()) + (cursor_in_line - hscroll) + 1, 1, cols);
            }
        }
    }

    frame += kBgBar;
    frame += pad_or_trim_plain(" " + build_bottom_bar(sess, snap, cols - 2), cols);
    frame += kReset;
    char cpos[48];
    std::snprintf(cpos, sizeof(cpos), "\033[%d;%dH\033[?25h", cur_row, cur_col);
    frame += cpos;
    write_frame_stdout(frame);
}

} // namespace sai
