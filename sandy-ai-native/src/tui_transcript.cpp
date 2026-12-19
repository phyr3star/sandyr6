#include "tui.hpp"

#include <algorithm>
#include <sstream>

namespace sai {
namespace {

constexpr const char* kReset = "\033[0m";
constexpr const char* kBold = "\033[1m";
constexpr const char* kDim = "\033[2m";
constexpr const char* kRed = "\033[31m";
constexpr const char* kGreen = "\033[32m";
constexpr const char* kYellow = "\033[33m";
constexpr const char* kCyan = "\033[36m";

void push_wrapped(std::vector<RenderedLine>& out, const std::string& prefix, const std::string& color,
                  const std::string& text, int max_w) {
    int p_vis = utf8_display_len(prefix);
    int avail = std::max(8, max_w - p_vis);
    if (text.empty()) {
        out.push_back({color + prefix + kReset, p_vis});
        return;
    }
    std::size_t pos = 0;
    bool first = true;
    std::string indent(static_cast<std::size_t>(p_vis), ' ');
    while (pos < text.size()) {
        std::size_t take = std::min<std::size_t>(static_cast<std::size_t>(avail), text.size() - pos);
        if (pos + take < text.size()) {
            std::size_t sp = text.rfind(' ', pos + take);
            if (sp != std::string::npos && sp > pos + static_cast<std::size_t>(avail / 3)) take = sp - pos;
        }
        std::string chunk = text.substr(pos, take);
        pos += take;
        while (pos < text.size() && text[pos] == ' ') ++pos;
        const std::string& pfx = first ? prefix : indent;
        out.push_back({color + pfx + chunk + kReset, p_vis + utf8_display_len(chunk)});
        first = false;
    }
}

} // namespace

std::vector<RenderedLine> NativeTui::build_transcript_lines(const Session& sess, int pane_w) const {
    std::vector<RenderedLine> lines;
    std::vector<TranscriptEntry> snap;
    {
        std::lock_guard<std::mutex> lk(sess.transcript_mtx);
        snap = sess.transcript;
    }
    if (snap.empty()) {
        lines.push_back({std::string(kDim) + "  Ready. Type a prompt or /help (Tab completes commands & file paths)." + kReset, 71});
        return lines;
    }

    for (const auto& entry : snap) {
        std::string badge = "[" + entry.header + "] ";
        bool in_code = false;
        std::istringstream ss(entry.text);
        std::string raw_line;
        bool first_line = true;
        while (std::getline(ss, raw_line)) {
            if (!raw_line.empty() && raw_line.back() == '\r') raw_line.pop_back();
            std::string pfx = first_line ? badge : "  ";
            if (first_line) {
                first_line = false;
                if (entry.role == MsgRole::User) {
                    push_wrapped(lines, pfx, std::string(kBold) + kGreen, raw_line, pane_w);
                    continue;
                }
            }
            if (entry.role == MsgRole::Diff) {
                std::string col = kReset;
                if (raw_line.rfind("+++", 0) == 0 || raw_line.rfind("---", 0) == 0) col = kBold;
                else if (raw_line.rfind("@@", 0) == 0) col = kCyan;
                else if (!raw_line.empty() && raw_line[0] == '+') col = kGreen;
                else if (!raw_line.empty() && raw_line[0] == '-') col = kRed;
                push_wrapped(lines, "  ", col, raw_line, pane_w);
                continue;
            }
            if (entry.role == MsgRole::Think) { push_wrapped(lines, pfx, kDim, raw_line, pane_w); continue; }
            if (entry.role == MsgRole::Error) { push_wrapped(lines, pfx, kRed, raw_line, pane_w); continue; }

            std::string trimmed = raw_line;
            while (!trimmed.empty() && (trimmed.front() == ' ' || trimmed.front() == '\t')) trimmed.erase(trimmed.begin());
            if (trimmed.rfind("```", 0) == 0 || trimmed.rfind("~~~", 0) == 0) {
                in_code = !in_code;
                std::string lang = trimmed.size() > 3 ? trimmed.substr(3) : "";
                std::string bar = in_code ? ("+-- " + (lang.empty() ? "code" : lang) + " ---") : "+----------";
                push_wrapped(lines, "  ", kYellow, bar, pane_w);
                continue;
            }
            if (in_code) push_wrapped(lines, "  | ", kCyan, raw_line, pane_w);
            else if (!trimmed.empty() && trimmed[0] == '#') push_wrapped(lines, pfx, std::string(kBold) + kCyan, raw_line, pane_w);
            else push_wrapped(lines, pfx, (entry.role == MsgRole::Info ? kDim : ""), raw_line, pane_w);
        }
        lines.push_back({"", 0});
    }
    return lines;
}

} // namespace sai
