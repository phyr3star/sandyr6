#include "analytics.hpp"

#include <algorithm>
#include <cstdio>
#include <sstream>

namespace sai {
namespace {

std::string fmt1(double v) {
    char b[32];
    std::snprintf(b, sizeof(b), "%.1f", v);
    return b;
}

} // namespace

void SessionAnalytics::record_turn(const ServerTimings& t, const LiveSnapshot& snap, bool loop_aborted) {
    ++turns;
    if (loop_aborted) ++loop_aborts;
    total_prompt_tok += t.prompt_n;
    total_cache_tok += t.cache_n;
    total_gen_tok += (t.predicted_n > 0 ? t.predicted_n : (snap.think_tok + snap.gen_tok));
    double pp = (t.prompt_per_second > 0.1) ? t.prompt_per_second : snap.pp_avg_tps;
    double tg = (t.predicted_per_second > 0.1) ? t.predicted_per_second : snap.avg_tps;
    if (pp > 0.1) {
        last_prefill_tps = pp;
        sum_prefill_tps += pp;
        ++n_prefill;
        peak_prefill_tps = std::max(peak_prefill_tps, pp);
    }
    if (tg > 0.1) {
        sum_decode_tps += tg;
        ++n_decode;
        peak_decode_tps = std::max(peak_decode_tps, tg);
    }
}

std::string SessionAnalytics::format_footer(
    const ServerTimings& t, const LiveSnapshot& snap, int ctx_used, int ctx_max, bool with_ram) const
{
    std::ostringstream ss;
    if (t.has_server_timings) {
        int tot_in = t.cache_n + t.prompt_n;
        ss << "[cache=" << t.cache_n;
        if (tot_in > 0) ss << " (" << (100 * t.cache_n / tot_in) << "%)";
        ss << " | prefill=" << t.prompt_n << " tok @ " << fmt1(t.prompt_per_second)
           << " t/s (TTFT " << fmt1(snap.ttft_s) << "s)"
           << " | gen=" << t.predicted_n << " tok @ " << fmt1(t.predicted_per_second) << " t/s";
    } else {
        ss << "[TTFT " << fmt1(snap.ttft_s) << "s";
        if (snap.pp_avg_tps > 0.1) ss << " (pp " << fmt1(snap.pp_avg_tps) << " t/s)";
        ss << " | gen=" << (snap.think_tok + snap.gen_tok) << " tok @ " << fmt1(snap.avg_tps) << " t/s";
    }
    if (ctx_max > 0) ss << " | ctx " << ctx_used << "/" << ctx_max;
    if (with_ram && snap.mem.valid) {
        ss << " | RAM " << fmt1(snap.mem.used_gb) << "/" << fmt1(snap.mem.total_gb) << "G";
    }
    ss << "]";
    return ss.str();
}

std::vector<std::string> SessionAnalytics::format_dashboard(
    int ctx_used, int ctx_max, const std::string& lane, const std::string& model) const
{
    int64_t tot_in = total_prompt_tok + total_cache_tok;
    double hit_pct = (tot_in > 0) ? (100.0 * static_cast<double>(total_cache_tok) / static_cast<double>(tot_in)) : 0.0;
    double avg_pp = (n_prefill > 0) ? (sum_prefill_tps / n_prefill) : 0.0;
    double avg_tg = (n_decode > 0) ? (sum_decode_tps / n_decode) : 0.0;
    MemInfo m = read_linux_mem_gb(0.0);
    std::string ram = m.valid ? (fmt1(m.used_gb) + " / " + fmt1(m.total_gb) + " GB") : "n/a";
    return {
        "Active Model:  " + lane + " (" + model + ") | ctx " + std::to_string(ctx_used) + "/" + std::to_string(ctx_max),
        "Turns:         " + std::to_string(turns) + " (loop-guard aborts: " + std::to_string(loop_aborts) + ")",
        "Prefill Speed: avg " + fmt1(avg_pp) + " t/s | peak " + fmt1(peak_prefill_tps) + " t/s | eval " + std::to_string(total_prompt_tok) + " tok",
        "KV Cache Hits: " + std::to_string(total_cache_tok) + " tok (" + fmt1(hit_pct) + "% saved)",
        "Decode Speed:  avg " + fmt1(avg_tg) + " t/s | peak " + fmt1(peak_decode_tps) + " t/s | gen " + std::to_string(total_gen_tok) + " tok",
        "System RAM:    " + ram
    };
}

std::string format_live_status_line(
    const LiveSnapshot& s, const std::string& lane_tag, bool auto_write, bool analytics, int max_cols)
{
    std::ostringstream ss;
    ss << "[" << lane_tag << "] ";
    std::string ram = (analytics && s.mem.valid)
        ? (" | RAM " + fmt1(s.mem.used_gb) + "/" + fmt1(s.mem.total_gb) + "G")
        : "";
    if (s.phase == "PREFILL") {
        if (s.pp_total > 0) {
            int pct = std::min(100, (100 * s.pp_processed) / s.pp_total);
            int filled = (pct + 5) / 10;
            std::string bar = "[";
            for (int k = 0; k < 10; ++k) bar += (k < filled ? "#" : "-");
            bar += "]";
            double spd = (s.pp_inst_tps > 0.1) ? s.pp_inst_tps : s.pp_avg_tps;
            int rem = std::max(0, s.pp_total - s.pp_processed);
            ss << "PREFILL " << pct << "% " << bar << " (" << s.pp_processed << "/" << s.pp_total;
            if (s.pp_cache > 0) ss << " c:" << s.pp_cache;
            ss << ") | " << fmt1(s.pp_avg_tps) << " t/s";
            if (s.pp_inst_tps > 0.1) ss << " (inst " << fmt1(s.pp_inst_tps) << ")";
            if (spd > 0.2 && rem > 0) ss << " ETA " << fmt1(rem / spd) << "s";
            ss << ram << " | " << fmt1(s.elapsed_s) << "s";
        } else if (analytics && s.last_prefill_tps > 0.5 && s.est_in_tok > 0) {
            int done = std::min(s.est_in_tok, static_cast<int>(s.elapsed_s * s.last_prefill_tps));
            int pct = std::min(99, (100 * done) / s.est_in_tok);
            double eta = std::max(0.0, (s.est_in_tok - done) / s.last_prefill_tps);
            ss << "PREFILL ~" << pct << "% (~" << s.est_in_tok << " tok @ ~" << fmt1(s.last_prefill_tps)
               << " t/s) ETA ~" << fmt1(eta) << "s" << ram << " | " << fmt1(s.elapsed_s) << "s";
        } else {
            ss << "PREFILL " << fmt1(s.elapsed_s) << "s | ~" << s.est_in_tok << "/" << s.ctx_max
               << " tok" << ram << " | Ctrl+C cancel";
        }
    } else if (s.phase == "THINK" || s.phase == "GEN") {
        ss << s.phase << " | " << fmt1(s.roll_tps) << " t/s (avg " << fmt1(s.avg_tps) << ")"
           << " | " << (s.think_tok + s.gen_tok) << " tok | TTFT " << fmt1(s.ttft_s) << "s";
        if (s.pp_avg_tps > 0.1) ss << " pp:" << fmt1(s.pp_avg_tps);
        ss << ram << " | " << fmt1(s.elapsed_s) << "s";
    } else {
        ss << "READY | write:" << (auto_write ? "AUTO" : "ASK") << ram << " | F2 sidebar | /help";
    }
    std::string out = ss.str();
    if (max_cols > 4 && static_cast<int>(out.size()) > max_cols) {
        out.resize(static_cast<std::size_t>(max_cols - 1));
        out.push_back('~');
    }
    return out;
}

} // namespace sai
