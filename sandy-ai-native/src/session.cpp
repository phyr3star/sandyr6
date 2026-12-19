#include "session.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace sai {

Session::Session(const CliConfig& cfg) {
    root = detect_repo_root(cfg.root_override);
    config = load_project_config(root);

    std::string sel = cfg.profile.empty() ? config.default_profile : cfg.profile;
    ModelProfile base_prof;
    if (auto it = config.profiles.find(sel); it != config.profiles.end()) base_prof = it->second;
    else base_prof.name = sel;

    std::string env_sel = sel;
    apply_env_overrides(base_prof, env_sel);
    if (cfg.profile.empty() && env_sel != sel) {
        if (auto it = config.profiles.find(env_sel); it != config.profiles.end()) {
            base_prof = it->second;
            apply_env_overrides(base_prof, env_sel);
        }
        sel = env_sel;
    }

    profile_name = sel.empty() ? "default" : sel;
    url = cfg.url_override.empty() ? base_prof.url : cfg.url_override;
    model = cfg.model_override.empty() ? base_prof.model : cfg.model_override;
    api_key = cfg.api_key_override.empty() ? base_prof.api_key : cfg.api_key_override;
    backend_pref = cfg.backend_override.empty() ? base_prof.backend : parse_backend_mode(cfg.backend_override);
    resolved_backend = (backend_pref == BackendMode::LlamaCpp) ? BackendMode::LlamaCpp : BackendMode::OpenAI;
    ctx = (cfg.ctx_override > 0) ? cfg.ctx_override : base_prof.ctx;
    ctx_explicit = (cfg.ctx_override > 0) || base_prof.ctx_explicit;
    temp = (cfg.temp_override >= 0.0) ? cfg.temp_override : base_prof.temp;
    max_tokens = cfg.max_tokens;
    max_think = cfg.max_think;
    timeout_s = cfg.timeout_s;
    stream = cfg.stream;
    auto_write = cfg.auto_write;
    use_dry = cfg.use_dry;
    loop_guard = cfg.loop_guard;
    analytics = cfg.analytics;
    system_prompt_file = cfg.system_prompt_file.empty() ? config.system_prompt_file : cfg.system_prompt_file;
    check_cmd = cfg.check_cmd_override.empty() ? config.check_cmd : cfg.check_cmd_override;
    max_file_tokens = (cfg.max_file_tokens_override >= 0) ? cfg.max_file_tokens_override : config.max_file_tokens;

    if (cfg.auto_map && config.auto_map) context_maps = auto_discover_context_maps(root);
    for (const auto& m : cfg.map_args) {
        std::string msg = add_context_map(m);
        if (!msg.empty()) push_log(MsgRole::Info, "map", msg);
    }
    for (const auto& rf : cfg.read_files) {
        std::string msg = add_file_path(rf, true, false);
        if (!msg.empty()) push_log(MsgRole::Info, "load", msg);
    }
    for (const auto& ef : cfg.edit_files) {
        std::string msg = add_file_path(ef, false, false);
        if (!msg.empty()) push_log(MsgRole::Info, "load", msg);
    }
}

void Session::push_log(MsgRole role, const std::string& header, const std::string& text) {
    std::lock_guard<std::mutex> lk(transcript_mtx);
    transcript.push_back({role, header, text});
}

void Session::append_streaming(bool is_think, const std::string& delta) {
    std::lock_guard<std::mutex> lk(transcript_mtx);
    MsgRole target = is_think ? MsgRole::Think : MsgRole::Assistant;
    if (!transcript.empty() && transcript.back().role == target) {
        transcript.back().text.append(delta);
    } else {
        transcript.push_back({target, is_think ? "think" : short_label(), delta});
    }
}

std::string Session::short_label() const {
    if (!profile_name.empty() && profile_name != "default") return profile_name;
    if (!model.empty()) {
        auto sl = model.rfind('/');
        std::string s = (sl == std::string::npos) ? model : model.substr(sl + 1);
        if (s.size() > 16) s.resize(16);
        return s;
    }
    return "ai";
}

std::vector<std::string> Session::profile_names() const {
    std::vector<std::string> out;
    for (const auto& [k, _] : config.profiles) out.push_back(k);
    return out;
}

std::string Session::probe_endpoint(bool update_model_if_empty) {
    auto sp = probe_server_info(url, api_key, model, backend_pref != BackendMode::OpenAI);
    if (!sp.ok) return "Server " + url + " unreachable (" + sp.error + ")";
    available_models = sp.models;
    resolved_backend = (backend_pref == BackendMode::Auto)
        ? (sp.is_llamacpp ? BackendMode::LlamaCpp : BackendMode::OpenAI)
        : backend_pref;
    if ((model.empty() || update_model_if_empty) && !sp.primary_model.empty()) model = sp.primary_model;
    if (!ctx_explicit && sp.detected_ctx > 0) ctx = sp.detected_ctx;
    return "Connected to " + url + " (model=" + (model.empty() ? "(auto)" : model) +
           ", backend=" + backend_mode_name(resolved_backend) + ", ctx=" + std::to_string(ctx) + ")";
}

std::string Session::switch_profile(const std::string& name) {
    auto it = config.profiles.find(name);
    if (it == config.profiles.end()) {
        std::string avail;
        for (const auto& [k, _] : config.profiles) { if (!avail.empty()) avail += ", "; avail += k; }
        return "Unknown profile '" + name + "'. Available: " + (avail.empty() ? "(none)" : avail);
    }
    const auto& p = it->second;
    profile_name = p.name; url = p.url; model = p.model; api_key = p.api_key;
    ctx = p.ctx; ctx_explicit = p.ctx_explicit; temp = p.temp; backend_pref = p.backend;
    return "Profile [" + profile_name + "] -> " + probe_endpoint(model.empty());
}

std::string Session::switch_url(const std::string& new_url) {
    url = new_url; ctx_explicit = false; model.clear();
    return probe_endpoint(true);
}

std::string Session::add_context_map(const std::string& rel) {
    auto p = resolve_repo_path(root, rel, true);
    if (!p) {
        auto m = search_repo_files(root, rel);
        if (m.size() == 1) p = root / m[0];
    }
    if (!p) return "Context map not found: " + rel;
    std::error_code ec;
    std::string norm = fs::relative(*p, root, ec).generic_string();
    if (std::find(context_maps.begin(), context_maps.end(), norm) == context_maps.end()) context_maps.push_back(norm);
    return "Loaded context map: " + norm + " (~" + std::to_string(est_tokens(read_file_text(*p))) + " tok)";
}

std::string Session::add_file_path(const std::string& rel, bool readonly, bool allow_create) {
    std::error_code ec;
    auto p = resolve_repo_path(root, rel, true);
    if (!p) {
        auto cand = resolve_repo_path(root, rel, false);
        if (cand && fs::is_directory(*cand, ec)) return "Path is a directory, not a file: " + fs::relative(*cand, root, ec).generic_string();
        auto matches = search_repo_files(root, rel);
        if (matches.size() == 1) p = root / matches[0];
        else if (matches.size() > 1) {
            std::ostringstream ss;
            ss << "Multiple matches for '" << rel << "':\n";
            for (std::size_t i = 0; i < std::min<std::size_t>(10, matches.size()); ++i) ss << "  " << matches[i] << "\n";
            if (matches.size() > 10) ss << "  ... (" << (matches.size() - 10) << " more)";
            return ss.str();
        } else if (allow_create && !readonly && cand) {
            if (cand->has_parent_path()) fs::create_directories(cand->parent_path(), ec);
            std::ofstream f(*cand, std::ios::binary);
            p = cand;
        } else {
            return "File not found in workspace (" + root.string() + "): " + rel;
        }
    }
    std::string norm = fs::relative(*p, root, ec).generic_string();
    auto& vec = readonly ? read_files : edit_files;
    if (std::find(vec.begin(), vec.end(), norm) == vec.end()) vec.push_back(norm);
    return std::string("Loaded ") + (readonly ? "(read-only) " : "") + norm + " (~" + std::to_string(est_tokens(read_file_text(*p))) + " tok)";
}

} // namespace sai
