#pragma once
// Zero-dependency INI config & model profile loader (project- & model-agnostic)
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace sai {

namespace fs = std::filesystem;

enum class BackendMode { Auto, LlamaCpp, OpenAI };

std::string backend_mode_name(BackendMode m);
BackendMode parse_backend_mode(const std::string& s);

struct ModelProfile {
    std::string name = "default";
    std::string url = "http://127.0.0.1:8080/v1";
    std::string model;          // empty => auto-discover from GET /v1/models
    std::string api_key;        // optional Bearer token
    int ctx = 16384;            // 0 or default; auto-probed from /props if available
    bool ctx_explicit = false;
    double temp = 0.20;
    BackendMode backend = BackendMode::Auto;
};

struct LoadedConfig {
    std::string default_profile = "default";
    std::string check_cmd;
    std::string system_prompt_file;
    int max_file_tokens = 0;    // 0 = disabled (no per-file budget warning)
    bool auto_map = true;
    std::map<std::string, ModelProfile> profiles;
    std::vector<std::string> loaded_sources;
};

// Parse INI text into an existing LoadedConfig (later calls override earlier values).
void parse_ini_text(const std::string& text, LoadedConfig& cfg);

// Load ~/.config/sandy-ai/config.ini (if present) then <root>/.sandy-ai.conf (if present).
LoadedConfig load_project_config(const fs::path& root);

// Apply environment variables (OPENAI_API_BASE / SANDY_AI_URL, OPENAI_API_KEY / SANDY_AI_API_KEY, etc.).
void apply_env_overrides(ModelProfile& prof, std::string& selected_profile);

} // namespace sai
