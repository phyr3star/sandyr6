#pragma once
// Native POSIX raw-mode split-pane TUI state, key events & render helpers
#include "session.hpp"
#include "tui_complete.hpp"

#include <atomic>
#include <deque>
#include <string>
#include <termios.h>
#include <vector>

namespace sai {

enum class KeyKind {
    None, Char, Enter, AltEnter, Backspace, Delete, Tab, ShiftTab,
    Left, Right, Up, Down, Home, End, PgUp, PgDn,
    F2, CtrlC, CtrlD, CtrlL, CtrlU, Esc, WheelUp, WheelDown
};

struct KeyEvent {
    KeyKind kind = KeyKind::None;
    char ch = 0;
};

struct RenderedLine {
    std::string ansi_text; // formatted with ANSI colors
    int vis_len = 0;       // visible column count
};

class NativeTui {
public:
    NativeTui();
    ~NativeTui();

    bool enter_raw_mode();
    void leave_raw_mode();
    bool is_raw() const { return raw_active_; }
    void query_size();
    KeyEvent poll_key(int timeout_ms);

    // Frame rendering
    void render(const Session& sess, bool busy, const std::string& confirm_prompt);

    // Input composer state
    std::string input_buf;
    std::size_t cursor_pos = 0;
    std::vector<std::string> cmd_history;
    int hist_idx = -1;
    std::string hist_draft;
    VisualCompleter completer;

    // Viewport state
    int rows = 30;
    int cols = 100;
    bool show_sidebar = true;
    int scroll_from_bottom = 0; // 0 = auto-follow bottom
    int last_total_lines = 0;
    int last_view_height = 10;

    // Input editing helpers (implemented in tui_input.cpp)
    // Returns true if user pressed Enter to submit input_buf.
    bool handle_input_key(const KeyEvent& ev, const Session& sess, bool busy, std::atomic<bool>& cancel_flag, bool& quit_req);

private:
    std::vector<RenderedLine> build_transcript_lines(const Session& sess, int pane_w) const;
    std::vector<std::string> build_sidebar_lines(const Session& sess, const LiveSnapshot& snap, int side_w, int body_h) const;
    std::string build_bottom_bar(const Session& sess, const LiveSnapshot& snap, int total_w) const;

    bool raw_active_ = false;
    struct termios orig_termios_{};
};

// Utility ANSI truncation / padding helpers shared across tui_*.cpp
std::string pad_or_trim_plain(const std::string& s, int width);
int utf8_display_len(std::string_view s);

} // namespace sai
