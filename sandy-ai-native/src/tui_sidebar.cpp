#include "tui.hpp"

#include <cstdio>

namespace sai {
namespace {

constexpr const char* kReset = "\033[0m";
constexpr const char* kBold = "\033[1m";
constexpr const char* kDim = "\033[2m";
constexpr const char* kGreen = "\033[32m";
constexpr const char* kYellow = "\033[33m";
constexpr const char* kCyan = "\033[36m";

std::string f1(double v) {
    char b[32];
    std::snprintf(b, sizeof(b), "%.1f", v);
    return b;
}

} // namespace

std::vector<std::string> NativeTui::build_sidebar_lines(
    const Session& sess, const LiveSnapshot& snap, int side_w, int body_h) const
{
    std::vector<std::string> out;
    auto push = [&](const char* col, const std::string& text) {
        if (static_cast<int>(out.size()) >= body_h) return;
        out.push_back(std::string(col) + pad_or_trim_plain(" " + text, side_w) + kReset);
    };

    push(kBold, "MAPS & FILES");
    for (const auto& m : sess.context_maps) push(kCyan, "> " + m);
    if (sess.context_maps.empty()) push(kDim, "(no map; /map <path>)");
    for (const auto& f : sess.edit_files) {
        int t = est_tokens(read_file_text(sess.root / f));
        push(kGreen, "E " + f + " (" + std::to_string(t) + "t)");
    }
    for (const auto& f : sess.read_files) {
        int t = est_tokens(read_file_text(sess.root / f));
        push(kDim, "R " + f + " (" + std::to_string(t) + "t)");
    }
    if (sess.edit_files.empty() && sess.read_files.empty()) {
        push(kDim, "(no files; /add <path>)");
    }

    push(kDim, std::string(static_cast<std::size_t>(std::max(4, side_w - 2)), '-'));
    push(kBold, "LIVE ANALYTICS");
    push(kCyan, "Phase:   " + snap.phase);
    if (snap.pp_total > 0) {
        int pct = (100 * snap.pp_processed) / snap.pp_total;
        push(kYellow, "Prefill: " + std::to_string(pct) + "% " + f1(snap.pp_avg_tps) + " t/s");
        if (snap.pp_inst_tps > 0.1) push(kDim, "  batch: " + f1(snap.pp_inst_tps) + " t/s");
        if (snap.pp_cache > 0) push(kGreen, "  cache: " + std::to_string(snap.pp_cache) + " tok");
    } else if (sess.stats.last_prefill_tps > 0.1) {
        push(kDim, "Prefill: last " + f1(sess.stats.last_prefill_tps) + " t/s");
    } else {
        push(kDim, "Prefill: --");
    }
    if (snap.think_tok + snap.gen_tok > 0) {
        push(kGreen, "Decode:  " + f1(snap.roll_tps) + " t/s (avg " + f1(snap.avg_tps) + ")");
        push(kDim, "Tokens:  " + std::to_string(snap.gen_tok) + " gen / " + std::to_string(snap.think_tok) + " thk");
        push(kDim, "TTFT:    " + f1(snap.ttft_s) + "s");
    }
    if (sess.stats.turns > 0) {
        int64_t tot_in = sess.stats.total_prompt_tok + sess.stats.total_cache_tok;
        int hit = (tot_in > 0) ? static_cast<int>(100 * sess.stats.total_cache_tok / tot_in) : 0;
        push(kDim, "Turns:   " + std::to_string(sess.stats.turns) + " | hit " + std::to_string(hit) + "%");
    }

    push(kDim, std::string(static_cast<std::size_t>(std::max(4, side_w - 2)), '-'));
    push(kBold, "CONTROLS");
    push(kDim, "Backend: " + backend_mode_name(sess.resolved_backend) + " (" + sess.profile_name + ")");
    push(kDim, "Guard:   DRY=" + std::string(sess.use_dry ? "ON" : "OFF") + " LOOP=" + (sess.loop_guard ? "ON" : "OFF"));
    push(kDim, "Write:   " + std::string(sess.auto_write ? "AUTO (/undo)" : "CONFIRM [y/N]"));
    push(kDim, "Stream:  " + std::string(sess.stream ? "SSE" : "JSON") + " | Stats:" + (sess.analytics ? "ON" : "OFF"));
    push(kDim, "PgUp/Dn  Scroll transcript");
    push(kDim, "F2       Toggle sidebar");
    push(kDim, "Ctrl+C   Cancel stream");
    return out;
}

std::string NativeTui::build_bottom_bar(const Session& sess, const LiveSnapshot& snap, int total_w) const {
    std::string tag = sess.short_label() + ":" + std::to_string(sess.ctx / 1024) + "k";
    return format_live_status_line(snap, tag, sess.auto_write, sess.analytics, total_w);
}

} // namespace sai
