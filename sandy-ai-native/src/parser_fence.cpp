#include "parser.hpp"

#include <algorithm>
#include <cctype>

namespace sai {
namespace {

std::string to_lower_str(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string_view trim_sv(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

struct FenceLine {
    bool ok = false;
    char ch = 0;
    std::size_t len = 0;
    std::string info;
};

FenceLine parse_fence_line(std::string_view raw) {
    while (!raw.empty() && (raw.back() == '\r' || raw.back() == '\n')) raw.remove_suffix(1);
    std::size_t i = 0;
    while (i < raw.size() && (raw[i] == ' ' || raw[i] == '\t')) ++i;
    if (i >= raw.size() || (raw[i] != '`' && raw[i] != '~')) return {};
    char fc = raw[i];
    std::size_t j = i;
    while (j < raw.size() && raw[j] == fc) ++j;
    if (j - i < 3) return {};
    std::string_view info = trim_sv(raw.substr(j));
    return {true, fc, j - i, std::string(info)};
}

std::vector<std::string_view> split_keep_nl(std::string_view text) {
    std::vector<std::string_view> lines;
    std::size_t pos = 0;
    while (pos < text.size()) {
        std::size_t nl = text.find('\n', pos);
        if (nl == std::string_view::npos) {
            lines.push_back(text.substr(pos));
            break;
        }
        lines.push_back(text.substr(pos, nl - pos + 1));
        pos = nl + 1;
    }
    return lines;
}

std::string first_info_lang(std::string_view info) {
    std::size_t p = info.find_first_of(" \t:");
    return to_lower_str(p == std::string_view::npos ? info : info.substr(0, p));
}

bool ends_with_md(std::string_view path) {
    if (path.size() < 3) return false;
    return to_lower_str(path.substr(path.size() - 3)) == ".md";
}

} // namespace

std::string safe_fence(std::string_view text) {
    std::size_t max_run = 0, cur = 0;
    for (char c : text) {
        if (c == '`') {
            ++cur;
            if (cur > max_run) max_run = cur;
        } else {
            cur = 0;
        }
    }
    return std::string(std::max<std::size_t>(3, max_run + 1), '`');
}

std::string strip_outer_fence(const std::string& content, std::string_view rel_path) {
    auto lines = split_keep_nl(content);
    if (lines.size() < 2) return content;
    FenceLine open = parse_fence_line(lines[0]);
    if (!open.ok) return content;

    std::size_t last_idx = lines.size() - 1;
    while (last_idx > 0 && trim_sv(lines[last_idx]).empty()) --last_idx;
    FenceLine close = parse_fence_line(lines[last_idx]);
    if (!close.ok || close.ch != open.ch || close.len < open.len || !close.info.empty()) {
        return content;
    }

    if (ends_with_md(rel_path)) {
        int depth = 0;
        for (std::size_t i = 1; i < last_idx; ++i) {
            FenceLine fl = parse_fence_line(lines[i]);
            if (fl.ok && fl.ch == open.ch && fl.len >= open.len) {
                if (depth == 0 && !fl.info.empty()) {
                    ++depth;
                } else if (depth > 0 && fl.info.empty()) {
                    --depth;
                } else {
                    return content;
                }
            }
        }
        if (depth != 0) return content;
    }

    std::string out;
    for (std::size_t i = 1; i < last_idx; ++i) out.append(lines[i]);
    return out;
}

std::vector<FencedBlock> extract_fenced_blocks(std::string_view text) {
    auto lines = split_keep_nl(text);
    std::vector<FencedBlock> blocks;
    std::size_t i = 0, n = lines.size();
    while (i < n) {
        FenceLine open = parse_fence_line(lines[i]);
        if (!open.ok) { ++i; continue; }
        std::string lang = first_info_lang(open.info);
        bool is_md = (lang == "md" || lang == "markdown");
        std::string prev_hdr;
        for (std::size_t j = i; j > 0; --j) {
            std::string_view t = trim_sv(lines[j - 1]);
            if (!t.empty()) { prev_hdr = std::string(t); break; }
        }
        std::string body;
        int depth = 0;
        ++i;
        while (i < n) {
            FenceLine fl = parse_fence_line(lines[i]);
            if (fl.ok && fl.ch == open.ch) {
                if (is_md && fl.len == open.len) {
                    if (!fl.info.empty()) {
                        ++depth;
                        body.append(lines[i]);
                        ++i;
                        continue;
                    } else if (depth > 0) {
                        --depth;
                        body.append(lines[i]);
                        ++i;
                        continue;
                    }
                }
                if (fl.len >= open.len && fl.info.empty() && depth == 0) {
                    ++i;
                    break;
                }
            }
            body.append(lines[i]);
            ++i;
        }
        blocks.push_back({std::move(prev_hdr), std::move(open.info), std::move(body)});
    }
    return blocks;
}

} // namespace sai
