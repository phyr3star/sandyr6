#include "http_client.hpp"
#include "json_mini.hpp"

#include <algorithm>
#include <cerrno>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace sai {
namespace {

std::string trim_base(std::string u) {
    while (!u.empty() && u.back() == '/') u.pop_back();
    return u;
}

struct ChunkDecoder {
    bool chunked = false;
    std::string raw;
    std::size_t rem = 0;
    int st = 0;

    void push(std::string_view data, std::string& out) {
        if (!chunked) { out.append(data); return; }
        raw.append(data);
        while (st != 3) {
            if (st == 0) {
                auto crlf = raw.find("\r\n");
                if (crlf == std::string::npos) return;
                std::string hex = raw.substr(0, crlf);
                if (auto semi = hex.find(';'); semi != std::string::npos) hex.resize(semi);
                rem = std::strtoull(hex.c_str(), nullptr, 16);
                raw.erase(0, crlf + 2);
                st = (rem == 0) ? 3 : 1;
            } else if (st == 1) {
                if (raw.empty()) return;
                std::size_t take = std::min(rem, raw.size());
                out.append(raw, 0, take); raw.erase(0, take); rem -= take;
                if (rem == 0) st = 2;
            } else {
                if (raw.size() < 2) return;
                raw.erase(0, 2); st = 0;
            }
        }
    }
};

} // namespace

ChatResult http_stream_chat(
    const ChatRequestOpts& opts,
    const std::vector<ChatMessage>& msgs,
    SpeedState* speed,
    LoopGuard* guard,
    std::atomic<bool>& cancel_flag,
    const std::function<void(bool is_think, const std::string& delta)>& on_delta)
{
    ChatResult res;
    std::string full_url = trim_base(opts.base_url) + "/chat/completions";
    ParsedUrl u = parse_http_url(full_url);
    if (!u.valid) { res.error = "Invalid URL: " + full_url; return res; }
    int fd = posix_connect_tcp(u.host, u.port, 5000, res.error);
    if (fd < 0) return res;

    std::string body = build_chat_payload_json(opts, msgs);
    std::string req = "POST " + u.path + " HTTP/1.1\r\nHost: " + u.host + ":" + std::to_string(u.port) +
                      "\r\nContent-Type: application/json\r\nAccept: " +
                      std::string(opts.stream ? "text/event-stream" : "application/json") + "\r\n";
    if (!opts.api_key.empty()) req += "Authorization: Bearer " + opts.api_key + "\r\n";
    req += "Content-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
    if (!posix_send_all(fd, req.data(), req.size(), 15000, &cancel_flag)) {
        ::close(fd);
        res.cancelled = cancel_flag.load();
        res.error = res.cancelled ? "Cancelled" : "HTTP send failed";
        return res;
    }

    std::string raw_hdr, decoded, sse_buf;
    bool got_hdr = false, done = false, in_think_tag = false;
    ChunkDecoder chdec;
    char buf[4096];
    int idle_ms = 0;
    const int timeout_ms = std::max(5, opts.timeout_s) * 1000;

    auto emit_tok = [&](bool is_t, const std::string& tok) {
        if (tok.empty()) return;
        (is_t ? res.reasoning : res.content) += tok;
        if (speed) speed->on_token(is_t);
        if (on_delta) on_delta(is_t, tok);
        if (guard) {
            std::string trip = guard->feed(is_t, tok);
            if (!trip.empty()) { res.loop_aborted = trip; done = true; }
        }
    };

    auto emit_content_tags = [&](std::string tok) {
        while (!tok.empty() && !done) {
            if (!in_think_tag) {
                auto p = tok.find("<think>");
                if (p == std::string::npos) { emit_tok(false, tok); break; }
                emit_tok(false, tok.substr(0, p)); tok.erase(0, p + 7); in_think_tag = true;
            } else {
                auto p = tok.find("</think>");
                if (p == std::string::npos) { emit_tok(true, tok); break; }
                emit_tok(true, tok.substr(0, p)); tok.erase(0, p + 8); in_think_tag = false;
            }
        }
    };

    auto process_sse = [&](const std::string& line) {
        if (line.rfind("data:", 0) != 0) return;
        std::size_t p = 5;
        while (p < line.size() && line[p] == ' ') ++p;
        std::string pl = line.substr(p);
        while (!pl.empty() && (pl.back() == '\r' || pl.back() == ' ')) pl.pop_back();
        if (pl == "[DONE]") { done = true; return; }
        Json chunk;
        if (!parse_json(pl, chunk)) return;
        extract_server_timings(chunk, res.timings);
        if (const Json* pp = chunk.get("prompt_progress"); pp && pp->is_obj() && speed && pp->int_or("total", 0) > 0) {
            speed->on_prefill_progress(static_cast<int>(pp->int_or("total", 0)),
                static_cast<int>(pp->int_or("processed", 0)),
                static_cast<int>(pp->int_or("cache", 0)), pp->num_or("time_ms", 0.0), true);
        }
        const Json* chs = chunk.get("choices");
        if (!chs || !chs->is_arr() || chs->arr.empty()) return;
        const Json* delta = chs->arr[0].get("delta");
        if (!delta || !delta->is_obj()) return;
        if (std::string rt = delta->str_or("reasoning_content", delta->str_or("reasoning", "")); !rt.empty()) emit_tok(true, rt);
        if (!done) emit_content_tags(delta->str_or("content", ""));
    };

    while (!done) {
        if (cancel_flag.load()) { res.cancelled = true; break; }
        struct pollfd pfd{fd, POLLIN, 0};
        int pr = ::poll(&pfd, 1, 100);
        if (pr == 0) { idle_ms += 100; if (idle_ms >= timeout_ms) { res.error = "HTTP read timeout"; break; } continue; }
        if (pr < 0) { if (errno == EINTR) continue; res.error = "poll() error"; break; }
        idle_ms = 0;
        ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n == 0) break;
        if (n < 0) { if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) continue; res.error = "recv() error"; break; }

        std::string_view piece(buf, static_cast<std::size_t>(n));
        if (!got_hdr) {
            raw_hdr.append(piece);
            auto hend = raw_hdr.find("\r\n\r\n");
            if (hend == std::string::npos) continue;
            got_hdr = true;
            std::string hpart = raw_hdr.substr(0, hend);
            if (auto sp = hpart.find(' '); sp != std::string::npos) res.http_status = std::atoi(hpart.c_str() + sp + 1);
            chdec.chunked = (hpart.find("chunked") != std::string::npos || hpart.find("Chunked") != std::string::npos);
            chdec.push(std::string_view(raw_hdr).substr(hend + 4), decoded);
            raw_hdr.clear();
        } else {
            chdec.push(piece, decoded);
        }
        if (opts.stream && res.http_status >= 200 && res.http_status < 300) {
            sse_buf.append(decoded); decoded.clear();
            for (std::size_t nl; !done && (nl = sse_buf.find('\n')) != std::string::npos;) {
                std::string line = sse_buf.substr(0, nl); sse_buf.erase(0, nl + 1);
                process_sse(line);
            }
        }
    }
    ::close(fd);

    if (res.cancelled) { res.error = "Cancelled"; return res; }
    if (!got_hdr) { if (res.error.empty()) res.error = "Empty response"; return res; }
    if (res.http_status < 200 || res.http_status >= 300) { res.error = "HTTP " + std::to_string(res.http_status) + ": " + decoded.substr(0, 300); return res; }
    if (!opts.stream) {
        Json obj;
        if (!parse_json(decoded, obj)) { res.error = "Invalid JSON"; return res; }
        extract_server_timings(obj, res.timings);
        const Json* chs = obj.get("choices");
        const Json* msg = (chs && chs->is_arr() && !chs->arr.empty()) ? chs->arr[0].get("message") : nullptr;
        if (msg && msg->is_obj()) {
            emit_tok(true, msg->str_or("reasoning_content", msg->str_or("reasoning", "")));
            if (!done) emit_content_tags(msg->str_or("content", ""));
        }
    }
    if (!res.loop_aborted.empty() && guard && guard->trim_chars() > 0) res.content = trim_loop_tail(res.content, guard->trim_chars());
    res.ok = res.error.empty();
    return res;
}

} // namespace sai
