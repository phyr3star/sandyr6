#include "parser.hpp"

#include <cctype>

namespace sai {

std::string path_from_fence_header(std::string_view prev_hdr, std::string_view info);

namespace {

std::string to_lower_e(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string_view trim_e(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

bool match_tag_line(std::string_view line, std::string_view& out_kind, std::string_view& out_path) {
    std::string_view t = trim_e(line);
    if (t.size() < 10 || t.rfind("<<<", 0) != 0 || t.substr(t.size() - 3) != ">>>") return false;
    std::string_view inner = trim_e(t.substr(3, t.size() - 6));
    if (inner.rfind("FILE ", 0) == 0) { out_kind = "FILE"; out_path = trim_e(inner.substr(5)); return !out_path.empty(); }
    if (inner.rfind("REPLACE ", 0) == 0) { out_kind = "REPLACE"; out_path = trim_e(inner.substr(8)); return !out_path.empty(); }
    return false;
}

std::string strip_rel_quotes(std::string_view s) {
    while (!s.empty() && (s.front() == '`' || s.front() == '"' || s.front() == '\'' || s.front() == ' ')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == '`' || s.back() == '"' || s.back() == '\'' || s.back() == ' ')) s.remove_suffix(1);
    return std::string(s);
}

} // namespace

std::vector<EditOp> parse_edits(
    std::string_view reply,
    const std::vector<std::string>& fallback_targets,
    bool allow_raw_fallback)
{
    std::vector<EditOp> edits;
    std::vector<std::string_view> lines;
    std::size_t pos = 0;
    while (pos < reply.size()) {
        std::size_t nl = reply.find('\n', pos);
        if (nl == std::string_view::npos) { lines.push_back(reply.substr(pos)); break; }
        lines.push_back(reply.substr(pos, nl - pos + 1));
        pos = nl + 1;
    }

    // Tier 1: <<<FILE path>>> ... <<<END>>> and <<<REPLACE path>>> <<<SEARCH>>> ... <<<WITH>>> ... <<<END>>>
    std::size_t i = 0;
    while (i < lines.size()) {
        std::string_view kind, raw_path;
        if (!match_tag_line(lines[i], kind, raw_path)) { ++i; continue; }
        std::string rel = strip_rel_quotes(raw_path);
        ++i;
        std::string block;
        while (i < lines.size()) {
            if (trim_e(lines[i]) == "<<<END>>>") { ++i; break; }
            std::string_view nk, np;
            if (match_tag_line(lines[i], nk, np)) break;
            block.append(lines[i]);
            ++i;
        }
        if (kind == "FILE") {
            edits.push_back({EditOp::Kind::File, rel, "", strip_outer_fence(block, rel)});
        } else {
            std::string search, with;
            int mode = 0;
            std::size_t bp = 0;
            while (bp < block.size()) {
                std::size_t nl = block.find('\n', bp);
                std::string_view ln = (nl == std::string::npos)
                    ? std::string_view(block.data() + bp, block.size() - bp)
                    : std::string_view(block.data() + bp, nl - bp + 1);
                bp = (nl == std::string::npos) ? block.size() : (nl + 1);
                std::string_view tv = trim_e(ln);
                if (tv == "<<<SEARCH>>>") { mode = 1; continue; }
                if (tv == "<<<WITH>>>") { mode = 2; continue; }
                if (mode == 1) search.append(ln);
                else if (mode == 2) with.append(ln);
            }
            if (mode == 2 && !search.empty()) edits.push_back({EditOp::Kind::Replace, rel, std::move(search), std::move(with)});
        }
    }
    if (!edits.empty()) return edits;

    // Tier 2: Markdown fenced blocks with path headers or colon info-strings
    auto blocks = extract_fenced_blocks(reply);
    for (const auto& b : blocks) {
        std::string path = path_from_fence_header(b.prev_header, b.info);
        if (!path.empty() && !trim_e(b.body).empty()) edits.push_back({EditOp::Kind::File, path, "", b.body});
    }
    if (!edits.empty()) return edits;

    // Tier 3: Single-target fallback (preserves raw .md with 1 embedded ```cpp snippet!)
    if (fallback_targets.size() == 1) {
        const std::string& tgt = fallback_targets[0];
        bool is_md = (tgt.size() >= 3 && to_lower_e(tgt.substr(tgt.size() - 3)) == ".md");
        if (blocks.size() == 1 && !trim_e(blocks[0].body).empty()) {
            std::size_t sp = blocks[0].info.find_first_of(" \t:");
            std::string lang = to_lower_e(sp == std::string::npos ? blocks[0].info : blocks[0].info.substr(0, sp));
            if (!is_md || lang.empty() || lang == "md" || lang == "markdown") {
                edits.push_back({EditOp::Kind::File, tgt, "", blocks[0].body});
                return edits;
            }
        }
        if (allow_raw_fallback && !trim_e(reply).empty()) {
            std::string raw(trim_e(reply));
            raw.push_back('\n');
            edits.push_back({EditOp::Kind::File, tgt, "", strip_outer_fence(raw, tgt)});
            return edits;
        }
    }
    return edits;
}

} // namespace sai
