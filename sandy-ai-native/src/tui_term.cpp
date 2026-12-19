#include "tui.hpp"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace sai {

namespace {
volatile sig_atomic_t g_resized = 0;
volatile sig_atomic_t g_term_sig = 0;
NativeTui* g_active_tui = nullptr;

void on_sigwinch(int) { g_resized = 1; }
void on_sigterm(int) { g_term_sig = 1; }
void atexit_restore() {
    if (g_active_tui) g_active_tui->leave_raw_mode();
}

void write_all_stdout(const char* p, std::size_t n) {
    while (n > 0) {
        ssize_t w = ::write(STDOUT_FILENO, p, n);
        if (w <= 0) {
            if (w < 0 && errno == EINTR) continue;
            break;
        }
        p += w;
        n -= static_cast<std::size_t>(w);
    }
}

bool read_byte_timeout(char& out, int timeout_ms) {
    struct pollfd pfd{STDIN_FILENO, POLLIN, 0};
    int pr = ::poll(&pfd, 1, timeout_ms);
    if (pr <= 0) return false;
    ssize_t n = ::read(STDIN_FILENO, &out, 1);
    return n == 1;
}
} // namespace

int utf8_display_len(std::string_view s) {
    int count = 0;
    for (unsigned char c : s) {
        if ((c & 0xC0u) != 0x80u) ++count;
    }
    return count;
}

std::string pad_or_trim_plain(const std::string& s, int width) {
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

NativeTui::NativeTui() { query_size(); }
NativeTui::~NativeTui() { leave_raw_mode(); }

void NativeTui::query_size() {
    struct winsize ws{};
    if (::ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
        cols = std::max(40, static_cast<int>(ws.ws_col));
        rows = std::max(12, static_cast<int>(ws.ws_row));
    }
}

bool NativeTui::enter_raw_mode() {
    if (!::isatty(STDIN_FILENO) || !::isatty(STDOUT_FILENO)) return false;
    if (::tcgetattr(STDIN_FILENO, &orig_termios_) != 0) return false;

    struct termios raw = orig_termios_;
    raw.c_iflag &= ~static_cast<tcflag_t>(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
    raw.c_oflag &= ~static_cast<tcflag_t>(OPOST);
    raw.c_cflag |= static_cast<tcflag_t>(CS8);
    raw.c_lflag &= ~static_cast<tcflag_t>(ECHO | ICANON | IEXTEN | ISIG);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;

    if (::tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) != 0) return false;
    raw_active_ = true;
    g_active_tui = this;
    std::atexit(atexit_restore);
    std::signal(SIGWINCH, on_sigwinch);
    std::signal(SIGTERM, on_sigterm);
    query_size();

    // Enter alternate screen buffer + enable SGR mouse wheel + clear screen
    const char* init_seq = "\033[?1049h\033[?1000h\033[?1006h\033[2J\033[H";
    write_all_stdout(init_seq, std::strlen(init_seq));
    return true;
}

void NativeTui::leave_raw_mode() {
    if (!raw_active_) return;
    const char* exit_seq = "\033[0m\033[?1006l\033[?1000l\033[?25h\033[?1049l";
    write_all_stdout(exit_seq, std::strlen(exit_seq));
    ::tcsetattr(STDIN_FILENO, TCSAFLUSH, &orig_termios_);
    raw_active_ = false;
    if (g_active_tui == this) g_active_tui = nullptr;
}

KeyEvent NativeTui::poll_key(int timeout_ms) {
    if (g_term_sig) return {KeyKind::CtrlD, 0};
    if (g_resized) {
        g_resized = 0;
        query_size();
    }
    char c = 0;
    if (!read_byte_timeout(c, timeout_ms)) return {};

    unsigned char uc = static_cast<unsigned char>(c);
    if (uc == 3) return {KeyKind::CtrlC, 0};
    if (uc == 4) return {KeyKind::CtrlD, 0};
    if (uc == 12) return {KeyKind::CtrlL, 0};
    if (uc == 21) return {KeyKind::CtrlU, 0};
    if (uc == 9) return {KeyKind::Tab, 0};
    if (uc == 13) return {KeyKind::Enter, 0};
    if (uc == 10) return {KeyKind::AltEnter, 0}; // Ctrl+J inserts newline
    if (uc == 127 || uc == 8) return {KeyKind::Backspace, 0};

    if (uc == 27) { // ESC sequence
        char s1 = 0;
        if (!read_byte_timeout(s1, 25)) return {KeyKind::Esc, 0};
        if (s1 == 13 || s1 == 10) return {KeyKind::AltEnter, 0};
        if (s1 == 'O') {
            char s2 = 0;
            if (read_byte_timeout(s2, 25)) {
                if (s2 == 'Q') return {KeyKind::F2, 0};
                if (s2 == 'H') return {KeyKind::Home, 0};
                if (s2 == 'F') return {KeyKind::End, 0};
            }
            return {};
        }
        if (s1 == '[') {
            std::string seq;
            char ch = 0;
            while (seq.size() < 24 && read_byte_timeout(ch, 20)) {
                seq.push_back(ch);
                if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == '~') break;
            }
            if (seq == "A") return {KeyKind::Up, 0};
            if (seq == "B") return {KeyKind::Down, 0};
            if (seq == "C") return {KeyKind::Right, 0};
            if (seq == "D") return {KeyKind::Left, 0};
            if (seq == "Z") return {KeyKind::ShiftTab, 0};
            if (seq == "H" || seq == "1~" || seq == "7~") return {KeyKind::Home, 0};
            if (seq == "F" || seq == "4~" || seq == "8~") return {KeyKind::End, 0};
            if (seq == "3~") return {KeyKind::Delete, 0};
            if (seq == "5~") return {KeyKind::PgUp, 0};
            if (seq == "6~") return {KeyKind::PgDn, 0};
            if (seq == "12~") return {KeyKind::F2, 0};
            // SGR mouse wheel: "<64;x;yM" (up) or "<65;x;yM" (down)
            if (!seq.empty() && seq[0] == '<') {
                int btn = std::atoi(seq.c_str() + 1);
                if (btn == 64) return {KeyKind::WheelUp, 0};
                if (btn == 65) return {KeyKind::WheelDown, 0};
            }
        }
        return {};
    }

    if (uc >= 32 && uc < 127) return {KeyKind::Char, c};
    return {};
}

} // namespace sai
