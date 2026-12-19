#include "http_client.hpp"
#include "json_mini.hpp"

#include <algorithm>
#include <sstream>

namespace sai {
namespace {

std::string trim_base_url(std::string u) {
    while (!u.empty() && u.back() == '/') u.pop_back();
    return u;
}

std::string origin_of_url(const std::string& url) {
    ParsedUrl u = parse_http_url(url);
    if (!u.valid) return trim_base_url(url);
    return "http://" + u.host + ":" + std::to_string(u.port);
}

} // namespace

ServerProbe probe_server_info(
    const std::string& base_url,
    const std::string& api_key,
    const std::string& fallback_model,
    bool probe_props)
{
    ServerProbe sp;
    int status = 0;
    std::string body, err;
    if (!posix_http_get(trim_base_url(base_url) + "/models", 2500, status, body, err, api_key)) {
        sp.error = err.empty() ? ("HTTP " + std::to_string(status)) : err;
        sp.primary_model = fallback_model;
        return sp;
    }
    sp.ok = true;
    Json root;
    if (parse_json(body, root)) {
        const Json* data = root.get("data");
        if (data && data->is_arr()) {
            for (const auto& item : data->arr) {
                if (!item.is_obj()) continue;
                std::string id = item.str_or("id", "");
                if (!id.empty()) sp.models.push_back(id);
                std::string owner = item.str_or("owned_by", "");
                if (owner == "llamacpp" || owner == "llama.cpp") sp.is_llamacpp = true;
                if (sp.detected_ctx == 0) {
                    int mctx = static_cast<int>(item.int_or("max_model_len", item.int_or("context_length", 0)));
                    if (const Json* meta = item.get("meta"); meta && meta->is_obj() && mctx == 0) {
                        mctx = static_cast<int>(meta->int_or("n_ctx_train", 0));
                    }
                    if (mctx > 0) sp.detected_ctx = mctx;
                }
            }
        }
    }
    sp.primary_model = !sp.models.empty() ? sp.models.front() : fallback_model;

    if (probe_props) {
        int pst = 0;
        std::string pbody, perr;
        if (posix_http_get(origin_of_url(base_url) + "/props", 500, pst, pbody, perr, api_key)) {
            Json pj;
            if (parse_json(pbody, pj) && pj.is_obj()) {
                if (const Json* dgs = pj.get("default_generation_settings"); dgs && dgs->is_obj()) {
                    sp.is_llamacpp = true;
                    int nctx = static_cast<int>(dgs->int_or("n_ctx", 0));
                    if (nctx > 0) sp.detected_ctx = nctx;
                }
            }
        }
    }
    return sp;
}

SlotProgress probe_slot_progress(const std::string& base_url, const std::string& api_key) {
    SlotProgress sp;
    int status = 0;
    std::string body, err;
    if (!posix_http_get(origin_of_url(base_url) + "/slots", 600, status, body, err, api_key)) return sp;
    Json root;
    if (!parse_json(body, root) || !root.is_arr() || root.arr.empty()) return sp;
    sp.supported = true;
    const Json* slot = &root.arr[0];
    for (const auto& s : root.arr) {
        if (s.is_obj() && s.bool_or("is_processing", false)) { slot = &s; break; }
    }
    const Json* pp = slot->get("prompt_progress");
    if (pp && pp->is_obj() && pp->int_or("total", 0) > 0) {
        sp.has_data = true;
        sp.total = static_cast<int>(pp->int_or("total", 0));
        sp.processed = static_cast<int>(pp->int_or("processed", 0));
        sp.cache = static_cast<int>(pp->int_or("cache", 0));
        sp.time_ms = pp->num_or("time_ms", 0.0);
        return sp;
    }
    int tot = static_cast<int>(slot->int_or("n_prompt_tokens", slot->int_or("n_tokens", 0)));
    if (tot > 0) {
        sp.has_data = true;
        sp.total = tot;
        sp.processed = std::min(tot, static_cast<int>(slot->int_or("n_past", slot->int_or("n_processed", 0))));
        sp.cache = static_cast<int>(slot->int_or("n_cache", 0));
    }
    return sp;
}

void extract_server_timings(const Json& obj, ServerTimings& out) {
    if (const Json* t = obj.get("timings"); t && t->is_obj()) {
        out.cache_n = static_cast<int>(t->int_or("cache_n", 0));
        out.prompt_n = static_cast<int>(t->int_or("prompt_n", 0));
        out.predicted_n = static_cast<int>(t->int_or("predicted_n", 0));
        out.prompt_per_second = t->num_or("prompt_per_second", 0.0);
        out.predicted_per_second = t->num_or("predicted_per_second", 0.0);
        out.has_server_timings = (out.predicted_per_second > 0.0 || out.prompt_n > 0);
        return;
    }
    if (const Json* u = obj.get("usage"); u && u->is_obj()) {
        int pt = static_cast<int>(u->int_or("prompt_tokens", 0));
        int ct = static_cast<int>(u->int_or("completion_tokens", 0));
        int cached = 0;
        if (const Json* ptd = u->get("prompt_tokens_details"); ptd && ptd->is_obj()) {
            cached = static_cast<int>(ptd->int_or("cached_tokens", 0));
        }
        if (pt > 0 || ct > 0) {
            out.cache_n = cached;
            out.prompt_n = std::max(0, pt - cached);
            out.predicted_n = ct;
        }
    }
}

std::string build_chat_payload_json(const ChatRequestOpts& opts, const std::vector<ChatMessage>& msgs) {
    std::ostringstream ss;
    ss << "{\"model\":\"" << json_escape(opts.model) << "\","
       << "\"temperature\":" << opts.temperature << ","
       << "\"max_tokens\":" << opts.max_tokens << ","
       << "\"stream\":" << (opts.stream ? "true" : "false") << ","
       << "\"top_p\":0.90,\"frequency_penalty\":0.15,\"presence_penalty\":0.10,";
    if (opts.backend == BackendMode::LlamaCpp) {
        ss << "\"top_k\":40,\"min_p\":0.05,\"repeat_penalty\":1.12,\"repeat_last_n\":128,";
        if (opts.stream && opts.return_progress) ss << "\"return_progress\":true,";
        if (opts.use_dry) {
            ss << "\"dry_multiplier\":0.8,\"dry_base\":1.75,\"dry_allowed_length\":3,\"dry_penalty_last_n\":512,";
        }
    } else if (opts.stream) {
        ss << "\"stream_options\":{\"include_usage\":true},";
    }
    ss << "\"messages\":[";
    for (std::size_t i = 0; i < msgs.size(); ++i) {
        if (i > 0) ss << ",";
        ss << "{\"role\":\"" << json_escape(msgs[i].role) << "\",\"content\":\"" << json_escape(msgs[i].content) << "\"}";
    }
    ss << "]}";
    return ss.str();
}

} // namespace sai
