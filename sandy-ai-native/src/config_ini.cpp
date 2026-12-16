#include "config_ini.hpp"
#include "paths.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace sai {
namespace {

std::string trim_ws(std::string_view s) {
    std::size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return std::string(s.substr(a, b - a));
}

std::string to_lo(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool parse_bool(const std::string& v, bool fallback) {
    std::string lo = to_lo(v);
    if (lo == "1" || lo == "true" || lo == "yes" || lo == "on") return true;
    if (lo == "0" || lo == "false" || lo == "no" || lo == "off") return false;
    return fallback;
}

std::string get_env_str(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
}

} // namespace

std::string backend_mode_name(BackendMode m) {
    switch (m) {
        case BackendMode::Auto: return "auto";
        case BackendMode::LlamaCpp: return "llamacpp";
        case BackendMode::OpenAI: return "openai";
    }
    return "auto";
}

BackendMode parse_backend_mode(const std::string& s) {
    std::string lo = to_lo(trim_ws(s));
    if (lo == "llamacpp" || lo == "llama.cpp" || lo == "llama-server" || lo == "llama") return BackendMode::LlamaCpp;
    if (lo == "openai" || lo == "generic" || lo == "standard" || lo == "vllm" || lo == "ollama") return BackendMode::OpenAI;
    return BackendMode::Auto;
}

void parse_ini_text(const std::string& text, LoadedConfig& cfg) {
    std::istringstream ss(text);
    std::string line;
    std::string section = "defaults";
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string t = trim_ws(line);
        if (t.empty() || t[0] == '#' || t[0] == ';') continue;
        if (t.front() == '[' && t.back() == ']') {
            section = trim_ws(std::string_view(t).substr(1, t.size() - 2));
            continue;
        }
        std::size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        std::string key = to_lo(trim_ws(std::string_view(t).substr(0, eq)));
        std::string val = trim_ws(std::string_view(t).substr(eq + 1));
        if (val.size() >= 2 && ((val.front() == '"' && val.back() == '"') ||
                                (val.front() == '\'' && val.back() == '\''))) {
            val = val.substr(1, val.size() - 2);
        }

        std::string sec_lo = to_lo(section);
        if (sec_lo == "defaults" || sec_lo == "general") {
            if (key == "profile" || key == "default_profile") cfg.default_profile = val;
            else if (key == "check_cmd") cfg.check_cmd = val;
            else if (key == "system_prompt_file" || key == "system") cfg.system_prompt_file = val;
            else if (key == "max_file_tokens") cfg.max_file_tokens = std::max(0, std::atoi(val.c_str()));
            else if (key == "auto_map") cfg.auto_map = parse_bool(val, true);
        } else if (sec_lo.rfind("profile.", 0) == 0 || sec_lo.rfind("profile:", 0) == 0) {
            std::string pname = trim_ws(section.substr(8));
            if (pname.empty()) continue;
            auto& prof = cfg.profiles[pname];
            prof.name = pname;
            if (key == "url" || key == "base_url" || key == "api_base") prof.url = val;
            else if (key == "model") prof.model = val;
            else if (key == "api_key") prof.api_key = val;
            else if (key == "ctx" || key == "context") {
                int c = std::atoi(val.c_str());
                if (c > 0) { prof.ctx = c; prof.ctx_explicit = true; }
            } else if (key == "temp" || key == "temperature") {
                prof.temp = std::atof(val.c_str());
            } else if (key == "backend") {
                prof.backend = parse_backend_mode(val);
            }
        }
    }
}

LoadedConfig load_project_config(const fs::path& root) {
    LoadedConfig cfg;
    cfg.profiles["default"] = ModelProfile{};

    auto try_file = [&](const fs::path& p) {
        std::error_code ec;
        if (!fs::is_regular_file(p, ec)) return;
        bool ok = false;
        std::string txt = read_file_text(p, &ok);
        if (ok && !txt.empty()) {
            parse_ini_text(txt, cfg);
            cfg.loaded_sources.push_back(p.string());
        }
    };

    std::string xdg = get_env_str("XDG_CONFIG_HOME");
    std::string home = get_env_str("HOME");
    if (!xdg.empty()) try_file(fs::path(xdg) / "sandy-ai/config.ini");
    else if (!home.empty()) try_file(fs::path(home) / ".config/sandy-ai/config.ini");

    try_file(root / ".sandy-ai.conf");
    return cfg;
}

void apply_env_overrides(ModelProfile& prof, std::string& selected_profile) {
    if (std::string p = get_env_str("SANDY_AI_PROFILE"); !p.empty()) selected_profile = p;
    if (std::string u = get_env_str("SANDY_AI_URL"); !u.empty()) prof.url = u;
    else if (std::string u2 = get_env_str("OPENAI_API_BASE"); !u2.empty()) prof.url = u2;
    if (std::string m = get_env_str("SANDY_AI_MODEL"); !m.empty()) prof.model = m;
    if (std::string k = get_env_str("SANDY_AI_API_KEY"); !k.empty()) prof.api_key = k;
    else if (std::string k2 = get_env_str("OPENAI_API_KEY"); !k2.empty()) prof.api_key = k2;
    if (std::string c = get_env_str("SANDY_AI_CTX"); !c.empty()) {
        int cv = std::atoi(c.c_str());
        if (cv > 0) { prof.ctx = cv; prof.ctx_explicit = true; }
    }
    if (std::string b = get_env_str("SANDY_AI_BACKEND"); !b.empty()) {
        prof.backend = parse_backend_mode(b);
    }
}

} // namespace sai
