#include "parser.hpp"
#include "paths.hpp"

#include <algorithm>
#include <cctype>
#include <set>

namespace sai {

namespace {
std::string to_lower_s(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string_view trim_view(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

bool is_path_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '-' || c == '/';
}

bool looks_like_file_path(std::string_view tok) {
    if (tok.size() < 3 || tok.rfind("http", 0) == 0) return false;
    std::size_t dot = tok.rfind('.');
    if (dot == std::string_view::npos || dot == 0 || dot + 1 >= tok.size()) return false;
    std::string_view ext = tok.substr(dot + 1);
    if (ext.size() > 8) return false;
    bool all_digits = true;
    for (char c : ext) {
        if (!std::isalnum(static_cast<unsigned char>(c))) return false;
        if (!std::isdigit(static_cast<unsigned char>(c))) all_digits = false;
    }
    if (all_digits) return false;
    for (char c : tok) if (!is_path_char(c)) return false;
    return true;
}

bool has_write_verb(std::string_view prompt) {
    static const std::set<std::string> kVerbs = {
        "write", "save", "create", "update", "edit", "modify", "rewrite",
        "generate", "put", "add", "append", "fill", "fix", "refactor", "summarize"
    };
    std::string cur;
    for (char c : prompt) {
        if (std::isalpha(static_cast<unsigned char>(c))) {
            cur.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        } else if (!cur.empty()) {
            if (kVerbs.count(cur)) return true;
            cur.clear();
        }
    }
    return !cur.empty() && kVerbs.count(cur) > 0;
}
} // namespace

std::string path_from_fence_header(std::string_view prev_hdr, std::string_view info) {
    std::size_t p = 0;
    while (p < info.size()) {
        while (p < info.size() && (info[p] == ' ' || info[p] == '\t' || info[p] == ':')) ++p;
        std::size_t q = p;
        while (q < info.size() && info[q] != ' ' && info[q] != '\t' && info[q] != ':') ++q;
        std::string_view tok = info.substr(p, q - p);
        if ((tok.find('/') != std::string_view::npos || tok.find('.') != std::string_view::npos) &&
            looks_like_file_path(tok)) {
            return std::string(tok);
        }
        p = q;
    }
    std::string_view h = trim_view(prev_hdr);
    while (!h.empty() && (h.front() == '#' || h.front() == '*' || h.front() == '`')) h.remove_prefix(1);
    h = trim_view(h);
    std::string lo = to_lower_s(h);
    for (const char* pfx : {"file:", "path:", "target:", "update:", "create:", "write:"}) {
        std::size_t len = std::char_traits<char>::length(pfx);
        if (lo.rfind(pfx, 0) == 0) { h = trim_view(h.substr(len)); break; }
    }
    while (!h.empty() && (h.back() == ':' || h.back() == '*' || h.back() == '`')) h.remove_suffix(1);
    while (!h.empty() && (h.front() == '*' || h.front() == '`')) h.remove_prefix(1);
    h = trim_view(h);
    return looks_like_file_path(h) ? std::string(h) : "";
}

std::pair<bool, std::vector<std::string>> detect_prompt_targets(
    std::string_view prompt,
    const std::filesystem::path& root,
    const std::vector<std::string>& edit_files)
{
    bool is_write = has_write_verb(prompt);
    std::vector<std::string> found;
    std::size_t i = 0, n = prompt.size();
    while (i < n) {
        while (i < n && !is_path_char(prompt[i])) ++i;
        std::size_t j = i;
        while (j < n && is_path_char(prompt[j])) ++j;
        if (j > i) {
            std::string_view tok = prompt.substr(i, j - i);
            while (!tok.empty() && (tok.back() == '.' || tok.back() == ',')) tok.remove_suffix(1);
            if (looks_like_file_path(tok)) {
                auto p = resolve_repo_path(root, tok, false);
                std::error_code ec;
                if (p && !std::filesystem::is_directory(*p, ec)) {
                    std::string rel = std::filesystem::relative(*p, root, ec).generic_string();
                    if (!rel.empty() && std::find(found.begin(), found.end(), rel) == found.end()) found.push_back(rel);
                }
            }
        }
        i = j;
    }
    if (found.empty() && is_write && edit_files.size() == 1) found.push_back(edit_files[0]);
    return {is_write, found};
}

} // namespace sai
