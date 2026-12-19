#include "analytics.hpp"
#include "guard.hpp"
#include "http_client.hpp"

#include <arpa/inet.h>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

#define CHECK(expr) do { if (!(expr)) { std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "]: " #expr "\n"; std::exit(1); } } while (0)

namespace {

struct MockServer {
    int listen_fd = -1;
    int port = 0;
    std::atomic<bool> stop{false};
    std::atomic<int> runaway_chunks_sent{0};
    std::atomic<bool> saw_bearer_auth{false};
    std::thread th;

    bool start() {
        listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
        if (listen_fd < 0) return false;
        int yes = 1;
        ::setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        sockaddr_in addr{}; addr.sin_family = AF_INET; addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (::bind(listen_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) return false;
        socklen_t alen = sizeof(addr);
        ::getsockname(listen_fd, reinterpret_cast<sockaddr*>(&addr), &alen);
        port = ntohs(addr.sin_port);
        if (::listen(listen_fd, 8) != 0) return false;
        th = std::thread([this]() { serve(); });
        return true;
    }

    void shutdown() {
        stop.store(true);
        if (listen_fd >= 0) { ::shutdown(listen_fd, SHUT_RDWR); ::close(listen_fd); listen_fd = -1; }
        if (th.joinable()) th.join();
    }

    static void send_str(int fd, const std::string& s) {
        for (std::size_t off = 0; off < s.size();) {
            ssize_t n = ::send(fd, s.data() + off, s.size() - off, MSG_NOSIGNAL);
            if (n <= 0) break;
            off += static_cast<std::size_t>(n);
        }
    }

    static void send_json(int fd, const std::string& body) {
        send_str(fd, "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                     std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
    }

    void serve() {
        while (!stop.load()) {
            int cfd = ::accept(listen_fd, nullptr, nullptr);
            if (cfd < 0) break;
            char rbuf[8192];
            ssize_t n = ::recv(cfd, rbuf, sizeof(rbuf) - 1, 0);
            if (n <= 0) { ::close(cfd); continue; }
            std::string req(rbuf, static_cast<std::size_t>(n));
            if (req.find("Authorization: Bearer test-secret") != std::string::npos) saw_bearer_auth.store(true);

            if (req.rfind("GET /v1/models", 0) == 0) {
                send_json(cfd, R"({"data":[{"id":"qwen-coder-7b","owned_by":"llamacpp"},{"id":"llama-3.2-3b"}]})");
            } else if (req.rfind("GET /props", 0) == 0) {
                send_json(cfd, R"({"default_generation_settings":{"n_ctx":32768}})");
            } else if (req.rfind("GET /slots", 0) == 0) {
                send_json(cfd, R"([{"id":0,"is_processing":true,"prompt_progress":{"total":4000,"cache":800,"processed":2400,"time_ms":5000}}])");
            } else if (req.find("\"OPENAI_TAG\"") != std::string::npos) {
                send_str(cfd, "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n"
                              "data: {\"choices\":[{\"delta\":{\"content\":\"<think>plan step</think>Hello\"}}]}\n\n"
                              "data: {\"choices\":[],\"usage\":{\"prompt_tokens\":500,\"completion_tokens\":12,\"prompt_tokens_details\":{\"cached_tokens\":200}}}\n\n"
                              "data: [DONE]\n\n");
            } else if (req.find("\"RUNAWAY\"") != std::string::npos) {
                send_str(cfd, "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n"
                              "data: {\"choices\":[{\"delta\":{\"content\":\"# Good\\n\"}}]}\n\n");
                for (int i = 0; i < 200; ++i) {
                    runaway_chunks_sent.fetch_add(1);
                    std::string chunk = "data: {\"choices\":[{\"delta\":{\"content\":\"This sentence repeats forever. \"}}]}\n\n";
                    if (::send(cfd, chunk.data(), chunk.size(), MSG_NOSIGNAL) <= 0) break;
                    ::usleep(5000);
                }
                send_str(cfd, "data: [DONE]\n\n");
            } else {
                send_str(cfd, "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n");
                const char* events[] = {
                    "data: {\"prompt_progress\":{\"total\":4000,\"cache\":800,\"processed\":1600,\"time_ms\":2000}}\n\n",
                    "data: {\"prompt_progress\":{\"total\":4000,\"cache\":800,\"processed\":2800,\"time_ms\":4000}}\n\n",
                    "data: {\"prompt_progress\":{\"total\":4000,\"cache\":800,\"processed\":4000,\"time_ms\":6000}}\n\n",
                    "data: {\"choices\":[{\"delta\":{\"reasoning_content\":\"plan \"}}]}\n\n",
                    "data: {\"choices\":[{\"delta\":{\"content\":\"# Result\\nOK\"}}],\"timings\":{\"cache_n\":800,\"prompt_n\":3200,\"prompt_per_second\":533.3,\"predicted_n\":3,\"predicted_per_second\":12.4}}\n\n",
                    "data: [DONE]\n\n"
                };
                for (const char* ev : events) {
                    char hex[32]; std::snprintf(hex, sizeof(hex), "%zx\r\n", std::strlen(ev));
                    send_str(cfd, std::string(hex) + ev + "\r\n"); ::usleep(8000);
                }
                send_str(cfd, "0\r\n\r\n");
            }
            ::close(cfd);
        }
    }
};

} // namespace

int run_http_sse_tests() {
    MockServer srv; CHECK(srv.start());
    std::string base = "http://127.0.0.1:" + std::to_string(srv.port) + "/v1";

    auto info = sai::probe_server_info(base, "test-secret", "fb", true);
    CHECK(info.ok && info.primary_model == "qwen-coder-7b" && info.models.size() == 2);
    CHECK(info.is_llamacpp && info.detected_ctx == 32768 && srv.saw_bearer_auth.load());

    auto sp = sai::probe_slot_progress(base, "test-secret");
    CHECK(sp.supported && sp.has_data && sp.processed == 2400 && sp.cache == 800);

    sai::ChatRequestOpts o_llama;
    o_llama.base_url = base; o_llama.model = info.primary_model; o_llama.api_key = "test-secret";
    o_llama.backend = sai::BackendMode::LlamaCpp; o_llama.stream = true; o_llama.use_dry = true; o_llama.return_progress = true;
    std::string pl_l = sai::build_chat_payload_json(o_llama, {{"user", "hi"}});
    CHECK(pl_l.find("\"return_progress\":true") != std::string::npos && pl_l.find("\"dry_multiplier\":0.8") != std::string::npos);

    sai::ChatRequestOpts o_oai = o_llama; o_oai.backend = sai::BackendMode::OpenAI;
    std::string pl_o = sai::build_chat_payload_json(o_oai, {{"user", "hi"}});
    CHECK(pl_o.find("dry_multiplier") == std::string::npos && pl_o.find("\"stream_options\":{\"include_usage\":true}") != std::string::npos);

    sai::SpeedState speed; speed.begin_turn(4000, 32768, 0.0);
    sai::LoopGuard guard(true, 1024); std::atomic<bool> cancel{false};
    auto res = sai::http_stream_chat(o_llama, {{"user", "hi"}}, &speed, &guard, cancel, nullptr);
    speed.end_turn();
    auto snap = speed.snapshot(true);
    CHECK(res.ok && res.content == "# Result\nOK" && res.reasoning == "plan ");
    CHECK(snap.pp_total == 4000 && snap.pp_processed == 4000 && res.timings.cache_n == 800);

    auto r_oai = sai::http_stream_chat(o_oai, {{"user", "OPENAI_TAG"}}, nullptr, nullptr, cancel, nullptr);
    CHECK(r_oai.ok && r_oai.reasoning == "plan step" && r_oai.content == "Hello");
    CHECK(r_oai.timings.cache_n == 200 && r_oai.timings.prompt_n == 300 && r_oai.timings.predicted_n == 12);
    std::cout << "  [PASS] Agnostic HTTP/SSE (LlamaCpp DRY+progress & strict OpenAI usage+<think>)\n";

    sai::LoopGuard g_run(true, 1024);
    auto r2 = sai::http_stream_chat(o_llama, {{"user", "RUNAWAY"}}, nullptr, &g_run, cancel, nullptr);
    CHECK(r2.ok && !r2.loop_aborted.empty() && srv.runaway_chunks_sent.load() < 30);
    std::cout << "  [PASS] Live POSIX socket loop-guard early abort (" << srv.runaway_chunks_sent.load() << " chunks)\n";

    srv.shutdown();
    return 0;
}
