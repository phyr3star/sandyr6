#pragma once
// Zero-dependency POSIX TCP HTTP/1.1 + SSE streaming client (OpenAI-compatible + llama.cpp)
#include "analytics.hpp"
#include "config_ini.hpp"
#include "guard.hpp"

#include <atomic>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace sai {

struct ChatMessage {
    std::string role;
    std::string content;
};

struct ParsedUrl {
    bool valid = false;
    std::string host;
    int port = 80;
    std::string path;
};

struct ChatRequestOpts {
    std::string base_url;
    std::string model;
    std::string api_key;
    BackendMode backend = BackendMode::OpenAI;
    double temperature = 0.20;
    int max_tokens = 3072;
    int timeout_s = 900;
    bool stream = true;
    bool use_dry = true;
    bool return_progress = true;
};

struct ChatResult {
    bool ok = false;
    bool cancelled = false;
    int http_status = 0;
    std::string error;
    std::string content;
    std::string reasoning;
    std::string loop_aborted;
    ServerTimings timings;
};

struct ServerProbe {
    bool ok = false;
    std::string primary_model;
    std::vector<std::string> models;
    bool is_llamacpp = false;
    int detected_ctx = 0;
    std::string error;
};

struct SlotProgress {
    bool supported = false;
    bool has_data = false;
    int total = 0;
    int processed = 0;
    int cache = 0;
    double time_ms = 0.0;
};

ParsedUrl parse_http_url(const std::string& url);
int posix_connect_tcp(const std::string& host, int port, int timeout_ms, std::string& err);
bool posix_send_all(int fd, const char* data, std::size_t len, int timeout_ms, std::atomic<bool>* cancel);
bool posix_http_get(const std::string& url, int timeout_ms, int& out_status,
                    std::string& out_body, std::string& err, const std::string& api_key = "");

ServerProbe probe_server_info(const std::string& base_url, const std::string& api_key,
                              const std::string& fallback_model = "", bool probe_props = true);
SlotProgress probe_slot_progress(const std::string& base_url, const std::string& api_key = "");
struct Json;
void extract_server_timings(const Json& obj, ServerTimings& out);
std::string build_chat_payload_json(const ChatRequestOpts& opts, const std::vector<ChatMessage>& msgs);

ChatResult http_stream_chat(
    const ChatRequestOpts& opts,
    const std::vector<ChatMessage>& msgs,
    SpeedState* speed,
    LoopGuard* guard,
    std::atomic<bool>& cancel_flag,
    const std::function<void(bool is_think, const std::string& delta)>& on_delta);

} // namespace sai
