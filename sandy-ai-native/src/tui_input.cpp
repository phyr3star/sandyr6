#include "tui.hpp"

#include <algorithm>

namespace sai {
namespace {

std::vector<std::string> all_loaded_files(const Session& sess) {
    std::vector<std::string> out = sess.edit_files;
    out.insert(out.end(), sess.read_files.begin(), sess.read_files.end());
    return out;
}

} // namespace

bool NativeTui::handle_input_key(
    const KeyEvent& ev,
    const Session& sess,
    bool busy,
    std::atomic<bool>& cancel_flag,
    bool& quit_req)
{
    switch (ev.kind) {
        case KeyKind::None:
            return false;
        case KeyKind::CtrlC:
            if (busy) {
                cancel_flag.store(true);
            } else if (!input_buf.empty()) {
                input_buf.clear();
                cursor_pos = 0;
                completer.close();
            } else {
                quit_req = true;
            }
            return false;
        case KeyKind::CtrlD:
            if (!busy && input_buf.empty()) quit_req = true;
            return false;
        case KeyKind::F2:
            show_sidebar = !show_sidebar;
            return false;
        case KeyKind::PgUp:
            scroll_from_bottom = std::min(std::max(0, last_total_lines - last_view_height),
                                          scroll_from_bottom + std::max(3, last_view_height / 2));
            return false;
        case KeyKind::PgDn:
            scroll_from_bottom = std::max(0, scroll_from_bottom - std::max(3, last_view_height / 2));
            return false;
        case KeyKind::WheelUp:
            scroll_from_bottom = std::min(std::max(0, last_total_lines - last_view_height), scroll_from_bottom + 3);
            return false;
        case KeyKind::WheelDown:
            scroll_from_bottom = std::max(0, scroll_from_bottom - 3);
            return false;
        case KeyKind::CtrlL:
            scroll_from_bottom = 0;
            return false;
        default:
            break;
    }

    if (busy) return false;

    auto refresh_popup = [&](bool force) {
        CompletionContext cctx{all_loaded_files(sess), sess.profile_names(), sess.available_models};
        completer.update(sess.root, input_buf, cursor_pos, force, cctx);
    };

    switch (ev.kind) {
        case KeyKind::Esc:
            completer.close();
            return false;
        case KeyKind::Char:
            input_buf.insert(cursor_pos, 1, ev.ch);
            ++cursor_pos;
            refresh_popup(false);
            return false;
        case KeyKind::AltEnter:
            input_buf.insert(cursor_pos, 1, '\n');
            ++cursor_pos;
            completer.close();
            return false;
        case KeyKind::Backspace:
            if (cursor_pos > 0) {
                input_buf.erase(cursor_pos - 1, 1);
                --cursor_pos;
            }
            refresh_popup(false);
            return false;
        case KeyKind::Delete:
            if (cursor_pos < input_buf.size()) input_buf.erase(cursor_pos, 1);
            refresh_popup(false);
            return false;
        case KeyKind::CtrlU:
            input_buf.clear();
            cursor_pos = 0;
            completer.close();
            return false;
        case KeyKind::Left:
            if (cursor_pos > 0) --cursor_pos;
            refresh_popup(false);
            return false;
        case KeyKind::Right:
            if (cursor_pos < input_buf.size()) ++cursor_pos;
            refresh_popup(false);
            return false;
        case KeyKind::Home:
            cursor_pos = 0;
            refresh_popup(false);
            return false;
        case KeyKind::End:
            cursor_pos = input_buf.size();
            refresh_popup(false);
            return false;
        case KeyKind::ShiftTab:
            if (completer.is_open()) {
                completer.move(-1);
            } else {
                refresh_popup(true);
            }
            return false;
        case KeyKind::Up:
            if (completer.is_open()) {
                completer.move(-1);
                return false;
            }
            if (!cmd_history.empty()) {
                if (hist_idx == -1) {
                    hist_draft = input_buf;
                    hist_idx = static_cast<int>(cmd_history.size()) - 1;
                } else if (hist_idx > 0) {
                    --hist_idx;
                }
                input_buf = cmd_history[static_cast<std::size_t>(hist_idx)];
                cursor_pos = input_buf.size();
            }
            return false;
        case KeyKind::Down:
            if (completer.is_open()) {
                completer.move(+1);
                return false;
            }
            if (hist_idx != -1) {
                if (hist_idx + 1 < static_cast<int>(cmd_history.size())) {
                    ++hist_idx;
                    input_buf = cmd_history[static_cast<std::size_t>(hist_idx)];
                } else {
                    hist_idx = -1;
                    input_buf = hist_draft;
                }
                cursor_pos = input_buf.size();
            }
            return false;
        case KeyKind::Tab:
            if (completer.is_open()) {
                bool was_cmd = completer.is_cmd_mode();
                completer.accept(input_buf, cursor_pos);
                if (was_cmd) refresh_popup(false);
            } else {
                refresh_popup(true);
                if (completer.is_open() && completer.items().size() == 1) {
                    bool was_cmd = completer.is_cmd_mode();
                    completer.accept(input_buf, cursor_pos);
                    if (was_cmd) refresh_popup(false);
                }
            }
            return false;
        case KeyKind::Enter: {
            if (completer.is_open() && completer.user_navigated()) {
                bool was_cmd = completer.is_cmd_mode();
                completer.accept(input_buf, cursor_pos);
                if (was_cmd) refresh_popup(false);
                return false;
            }
            completer.close();
            std::string trimmed = input_buf;
            while (!trimmed.empty() && (trimmed.front() == ' ' || trimmed.front() == '\t' || trimmed.front() == '\n')) trimmed.erase(trimmed.begin());
            if (trimmed.empty()) return false;
            cmd_history.push_back(input_buf);
            hist_idx = -1;
            scroll_from_bottom = 0;
            return true;
        }
        default:
            return false;
    }
}

} // namespace sai
