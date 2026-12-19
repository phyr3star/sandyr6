#pragma once
// Project-agnostic workspace root discovery, CLI config & sandboxed path resolution
#include "config_ini.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sai {

namespace fs = std::filesystem;

constexpr double kBytesPerToken = 3.3;

struct CliConfig {
    std::string root_override;
    std::string profile;
    std::string url_override;
    std::string model_override;
    std::string api_key_override;
    std::string backend_override;
    std::string system_prompt_file;
    std::string check_cmd_override;
    int ctx_override = 0;
    int max_file_tokens_override = -1; // -1 = use config (default 0 = off)
    double temp_override = -1.0;
    int max_tokens = 3072;
    int max_think = 1024;
    int timeout_s = 900;
    bool auto_map = true;
    bool auto_write = false;
    bool plain = false;
    bool stream = true;
    bool use_dry = true;
    bool loop_guard = true;
    bool analytics = true;
    std::vector<std::string> map_args;
    std::vector<std::string> read_files;
    std::vector<std::string> edit_files;
    std::string oneshot_prompt;
    bool show_help = false;
};

fs::path detect_repo_root(const std::string& explicit_root = "");
std::vector<std::string> auto_discover_context_maps(const fs::path& root);
int est_tokens(std::string_view text);
bool is_in_repo(const fs::path& root, const fs::path& p);
std::optional<fs::path> resolve_repo_path(const fs::path& root, std::string_view rel, bool must_exist = false);
std::vector<std::string> search_repo_files(const fs::path& root, std::string_view query);
std::string read_file_text(const fs::path& p, bool* ok = nullptr);
bool parse_cli_args(int argc, char** argv, CliConfig& cfg, std::string& err);
void print_cli_usage();

extern const char* kSystemBasePrompt;

} // namespace sai
