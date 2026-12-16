#pragma once
// 3-Tier Markdown-safe edit parser, nested fence scanner & prompt target detector
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sai {

struct FencedBlock {
    std::string prev_header;
    std::string info;
    std::string body;
};

struct EditOp {
    enum class Kind { File, Replace };
    Kind kind = Kind::File;
    std::string rel_path;
    std::string search;
    std::string content;
};

std::string safe_fence(std::string_view text);
std::string strip_outer_fence(const std::string& content, std::string_view rel_path = "");
std::vector<FencedBlock> extract_fenced_blocks(std::string_view text);
std::pair<bool, std::vector<std::string>> detect_prompt_targets(
    std::string_view prompt,
    const std::filesystem::path& root,
    const std::vector<std::string>& edit_files);

std::vector<EditOp> parse_edits(
    std::string_view reply,
    const std::vector<std::string>& fallback_targets = {},
    bool allow_raw_fallback = false);

} // namespace sai
