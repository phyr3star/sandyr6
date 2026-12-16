#include "http_client.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace sai {

ParsedUrl parse_http_url(const std::string& url) {
    ParsedUrl u;
    std::size_t pos = 0;
    if (url.rfind("http://", 0) == 0) pos = 7;
    else if (url.rfind("https://", 0) == 0) return u; // loopback HTTP only
    std::size_t slash = url.find('/', pos);
    std::string hostport = (slash == std::string::npos) ? url.substr(pos) : url.substr(pos, slash - pos);
    u.path = (slash == std::string::npos) ? "/" : url.substr(slash);
    std::size_t colon = hostport.rfind(':');
    if (colon != std::string::npos) {
        u.host = hostport.substr(0, colon);
        u.port = std::atoi(hostport.substr(colon + 1).c_str());
    } else {
        u.host = hostport;
        u.port = 80;
    }
    u.valid = !u.host.empty() && u.port > 0 && u.port <= 65535;
    return u;
}

int posix_connect_tcp(const std::string& host, int port, int timeout_ms, std::string& err) {
    struct addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    std::string port_s = std::to_string(port);
    struct addrinfo* res = nullptr;
    int gai = ::getaddrinfo(host.c_str(), port_s.c_str(), &hints, &res);
    if (gai != 0 || !res) {
        err = std::string("DNS/host lookup failed: ") + ::gai_strerror(gai);
        return -1;
    }

    int fd = -1;
    for (struct addrinfo* p = res; p; p = p->ai_next) {
        fd = ::socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) continue;
        int flags = ::fcntl(fd, F_GETFL, 0);
        if (flags >= 0) ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        int rc = ::connect(fd, p->ai_addr, p->ai_addrlen);
        if (rc == 0) break;
        if (errno == EINPROGRESS) {
            struct pollfd pfd{fd, POLLOUT, 0};
            int pr = ::poll(&pfd, 1, timeout_ms);
            if (pr > 0) {
                int so_err = 0;
                socklen_t slen = sizeof(so_err);
                if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &slen) == 0 && so_err == 0) {
                    break;
                }
                err = std::string("Connect failed: ") + std::strerror(so_err);
            } else {
                err = "Connect timed out";
            }
        } else {
            err = std::string("Connect error: ") + std::strerror(errno);
        }
        ::close(fd);
        fd = -1;
    }
    ::freeaddrinfo(res);
    return fd;
}

bool posix_send_all(int fd, const char* data, std::size_t len, int timeout_ms, std::atomic<bool>* cancel) {
    std::size_t sent = 0;
    int waited = 0;
    while (sent < len) {
        if (cancel && cancel->load()) return false;
        struct pollfd pfd{fd, POLLOUT, 0};
        int pr = ::poll(&pfd, 1, 100);
        if (pr == 0) {
            waited += 100;
            if (waited >= timeout_ms) return false;
            continue;
        }
        if (pr < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        ssize_t n = ::send(fd, data + sent, len - sent, MSG_NOSIGNAL);
        if (n <= 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) continue;
            return false;
        }
        sent += static_cast<std::size_t>(n);
    }
    return true;
}

static std::string decode_chunked_body(std::string_view raw) {
    std::string out;
    std::size_t i = 0;
    while (i < raw.size()) {
        std::size_t crlf = raw.find("\r\n", i);
        if (crlf == std::string_view::npos) break;
        std::string hex(raw.substr(i, crlf - i));
        std::size_t semi = hex.find(';');
        if (semi != std::string::npos) hex.resize(semi);
        std::size_t chunk_sz = std::strtoull(hex.c_str(), nullptr, 16);
        i = crlf + 2;
        if (chunk_sz == 0) break;
        if (i + chunk_sz > raw.size()) {
            out.append(raw.substr(i));
            break;
        }
        out.append(raw.substr(i, chunk_sz));
        i += chunk_sz + 2;
    }
    return out;
}

bool posix_http_get(const std::string& url, int timeout_ms, int& out_status,
                    std::string& out_body, std::string& err, const std::string& api_key) {
    out_status = 0;
    out_body.clear();
    ParsedUrl u = parse_http_url(url);
    if (!u.valid) { err = "Invalid HTTP URL: " + url; return false; }
    int fd = posix_connect_tcp(u.host, u.port, timeout_ms, err);
    if (fd < 0) return false;

    std::string req = "GET " + u.path + " HTTP/1.1\r\n"
                      "Host: " + u.host + ":" + std::to_string(u.port) + "\r\n"
                      "Accept: application/json\r\n";
    if (!api_key.empty()) req += "Authorization: Bearer " + api_key + "\r\n";
    req += "Connection: close\r\n\r\n";
    if (!posix_send_all(fd, req.data(), req.size(), timeout_ms, nullptr)) {
        ::close(fd);
        err = "Failed to send HTTP GET";
        return false;
    }

    std::string raw;
    char buf[4096];
    int waited = 0;
    while (true) {
        struct pollfd pfd{fd, POLLIN, 0};
        int pr = ::poll(&pfd, 1, 100);
        if (pr == 0) {
            waited += 100;
            if (waited >= timeout_ms) break;
            continue;
        }
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0) break;
        raw.append(buf, static_cast<std::size_t>(n));
        if (raw.size() > 2 * 1024 * 1024) break;
    }
    ::close(fd);

    std::size_t hdr_end = raw.find("\r\n\r\n");
    if (hdr_end == std::string::npos) { err = "Malformed HTTP response"; return false; }
    std::string hdr = raw.substr(0, hdr_end);
    std::string body = raw.substr(hdr_end + 4);
    std::size_t sp1 = hdr.find(' ');
    if (sp1 != std::string::npos) out_status = std::atoi(hdr.c_str() + sp1 + 1);
    bool is_chunked = (hdr.find("chunked") != std::string::npos || hdr.find("Chunked") != std::string::npos);
    out_body = is_chunked ? decode_chunked_body(body) : std::move(body);
    return out_status >= 200 && out_status < 300;
}

} // namespace sai
