#include "guard.hpp"

#include <algorithm>
#include <cctype>
#include <vector>

namespace sai {
namespace {

bool is_ws(std::string_view s) {
    for (unsigned char c : s) if (!std::isspace(c)) return false;
    return true;
}

bool is_trivial_ln(std::string_view ln) {
    while (!ln.empty() && std::isspace(static_cast<unsigned char>(ln.front()))) ln.remove_prefix(1);
    while (!ln.empty() && std::isspace(static_cast<unsigned char>(ln.back()))) ln.remove_suffix(1);
    if (ln.empty()) return true;
    if (ln.size() == 1 && std::string_view("{}()[];,").find(ln[0]) != std::string_view::npos) return true;
    return ln == "```" || ln == "~~~" || ln == "---" || ln == "===";
}

std::string norm_ln(std::string_view ln) {
    std::size_t i = 0, n = ln.size();
    while (i < n && std::isspace(static_cast<unsigned char>(ln[i]))) ++i;
    if (i + 1 < n && (ln[i] == '-' || ln[i] == '*' || ln[i] == '+') && std::isspace(static_cast<unsigned char>(ln[i + 1]))) {
        i += 2;
    } else if (i < n && std::isdigit(static_cast<unsigned char>(ln[i]))) {
        std::size_t j = i;
        while (j < n && std::isdigit(static_cast<unsigned char>(ln[j]))) ++j;
        if (j + 1 < n && (ln[j] == '.' || ln[j] == ')' || ln[j] == ':') && std::isspace(static_cast<unsigned char>(ln[j + 1]))) i = j + 2;
    }
    std::string out;
    bool prev_sp = true;
    for (; i < n; ++i) {
        unsigned char c = static_cast<unsigned char>(ln[i]);
        if (std::isspace(c)) { if (!prev_sp) { out.push_back(' '); prev_sp = true; } }
        else { out.push_back(static_cast<char>(c)); prev_sp = false; }
    }
    if (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::vector<std::string_view> split_ln(const std::string& s) {
    std::vector<std::string_view> res;
    std::size_t pos = 0;
    while (pos < s.size()) {
        std::size_t nl = s.find('\n', pos);
        if (nl == std::string::npos) { res.emplace_back(s.data() + pos, s.size() - pos); break; }
        res.emplace_back(s.data() + pos, nl - pos + 1);
        pos = nl + 1;
    }
    return res;
}

} // namespace

LoopGuard::LoopGuard(bool enabled, int max_think_tokens)
    : enabled_(enabled), max_think_tokens_(max_think_tokens) {}

std::string LoopGuard::feed(bool is_think, std::string_view chunk) {
    if (!enabled_ || chunk.empty()) return {};
    if (is_think) {
        ++think_tok_;
        think_buf_.append(chunk);
        if (think_buf_.size() > 2400) think_buf_.erase(0, think_buf_.size() - 2400);
        if (max_think_tokens_ > 0 && think_tok_ > max_think_tokens_) {
            return (tripped_reason_ = "runaway <think> exceeded " + std::to_string(max_think_tokens_) + " tokens");
        }
        if (think_tok_ % 4 == 0) {
            std::size_t tr = 0;
            std::string r = check_buffer(think_buf_, "think", tr);
            if (!r.empty()) { tripped_reason_ = r; trim_chars_ = 0; return r; }
        }
        return {};
    }
    ++content_tok_;
    content_buf_.append(chunk);
    if (content_buf_.size() > 3000) content_buf_.erase(0, content_buf_.size() - 3000);
    if (content_tok_ % 3 == 0 || chunk.find('\n') != std::string_view::npos) {
        std::size_t tr = 0;
        std::string r = check_buffer(content_buf_, "output", tr);
        if (!r.empty()) { tripped_reason_ = r; trim_chars_ = tr; return r; }
    }
    return {};
}

std::string LoopGuard::check_buffer(const std::string& buf, const char* label, std::size_t& out_trim) {
    const std::size_t n = buf.size();
    if (n >= 32) {
        std::string_view anchor(buf.data() + n - 10, 10);
        if (!is_ws(anchor)) {
            std::size_t win0 = (n > 1500) ? (n - 1500) : 0;
            int checked = 0;
            std::size_t pos = buf.rfind(anchor, n - 11);
            while (pos != std::string::npos && pos >= win0 && checked < 16) {
                std::size_t p = (n - 10) - pos;
                if (p >= 4 && p <= 450) {
                    std::size_t need = (p >= 16) ? 3 : 5;
                    if (n >= p * need) {
                        std::string_view unit(buf.data() + n - p, p);
                        bool ok = !is_ws(unit);
                        for (std::size_t r = 1; ok && r < need; ++r) {
                            ok = (std::string_view(buf.data() + n - p * (r + 1), p) == unit);
                        }
                        if (ok) {
                            std::size_t k = need;
                            while (n >= p * (k + 1) && std::string_view(buf.data() + n - p * (k + 1), p) == unit) ++k;
                            out_trim = p * (k - 1);
                            return std::string(label) + " repeating " + std::to_string(p) + "-char cycle (" + std::to_string(k) + "x)";
                        }
                    }
                }
                if (pos == 0) break;
                pos = buf.rfind(anchor, pos - 1);
                ++checked;
            }
        }
    }
    auto raw = split_ln(buf);
    if (raw.size() >= 6) {
        std::size_t st = (raw.size() > 18) ? (raw.size() - 18) : 0;
        std::vector<std::string> nm;
        for (std::size_t i = st; i < raw.size(); ++i) if (!is_trivial_ln(raw[i])) nm.push_back(norm_ln(raw[i]));
        if (nm.size() >= 4 && nm.back().size() >= 14) {
            const std::string& last = nm.back();
            if (nm[nm.size() - 2] == last && nm[nm.size() - 3] == last) {
                out_trim = tail_repeat_chars(buf, last);
                return std::string(label) + " repeating line 3x consecutively";
            }
            int cnt = 0;
            for (std::size_t i = (nm.size() > 14 ? nm.size() - 14 : 0); i < nm.size(); ++i) if (nm[i] == last) ++cnt;
            if (cnt >= 4) { out_trim = tail_repeat_chars(buf, last); return std::string(label) + " repeating line 4x in window"; }
        }
        if (nm.size() >= 6) {
            std::size_t m = nm.size();
            if (nm[m - 2].size() + nm[m - 1].size() >= 20 &&
                nm[m - 4] == nm[m - 2] && nm[m - 3] == nm[m - 1] &&
                nm[m - 6] == nm[m - 2] && nm[m - 5] == nm[m - 1]) {
                out_trim = tail_repeat_chars(buf, nm[m - 2]);
                return std::string(label) + " repeating 2-line block 3x";
            }
        }
    }
    return {};
}

std::size_t LoopGuard::tail_repeat_chars(const std::string& buf, const std::string& target_norm) {
    auto lines = split_ln(buf);
    int first_idx = -1;
    int low = std::max(0, static_cast<int>(lines.size()) - 20);
    for (int i = static_cast<int>(lines.size()) - 1; i >= low; --i) {
        if (norm_ln(lines[static_cast<std::size_t>(i)]) == target_norm) first_idx = i;
    }
    if (first_idx < 0 || static_cast<std::size_t>(first_idx + 1) >= lines.size()) return 0;
    std::size_t sum = 0;
    for (std::size_t i = static_cast<std::size_t>(first_idx + 1); i < lines.size(); ++i) sum += lines[i].size();
    return sum;
}

std::string trim_loop_tail(const std::string& text, std::size_t trim_chars) {
    if (trim_chars == 0 || trim_chars >= text.size()) return text;
    std::string out = text.substr(0, text.size() - trim_chars);
    while (!out.empty() && std::isspace(static_cast<unsigned char>(out.back()))) out.pop_back();
    out.push_back('\n');
    return out;
}

} // namespace sai
