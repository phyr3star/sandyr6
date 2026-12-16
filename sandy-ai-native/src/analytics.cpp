#include "analytics.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace sai {

namespace {
std::mutex g_mem_mtx;
Clock::time_point g_mem_ts{};
bool g_mem_init = false;
MemInfo g_mem_cached{};
} // namespace

MemInfo read_linux_mem_gb(double ttl_s) {
    std::lock_guard<std::mutex> lk(g_mem_mtx);
    auto now = Clock::now();
    if (g_mem_init && ttl_s > 0.0 &&
        std::chrono::duration<double>(now - g_mem_ts).count() < ttl_s) {
        return g_mem_cached;
    }
    MemInfo m;
    std::ifstream f("/proc/meminfo");
    if (f.is_open()) {
        std::string line;
        double total_kb = 0.0, avail_kb = 0.0;
        while (std::getline(f, line)) {
            if (line.rfind("MemTotal:", 0) == 0) {
                std::istringstream ss(line.substr(9));
                ss >> total_kb;
            } else if (line.rfind("MemAvailable:", 0) == 0) {
                std::istringstream ss(line.substr(13));
                ss >> avail_kb;
            }
            if (total_kb > 0.0 && avail_kb > 0.0) break;
        }
        if (total_kb > 0.0) {
            m.valid = true;
            m.total_gb = total_kb / (1024.0 * 1024.0);
            m.used_gb = std::max(0.0, (total_kb - avail_kb) / (1024.0 * 1024.0));
        }
    }
    g_mem_cached = m;
    g_mem_ts = now;
    g_mem_init = true;
    return m;
}

void SpeedState::begin_turn(int est_in_tok, int ctx_max, double last_prefill_tps) {
    std::lock_guard<std::mutex> lk(mtx_);
    active_ = true;
    t_start_ = Clock::now();
    has_first_tok_ = false;
    phase_ = "PREFILL";
    est_in_tok_ = est_in_tok;
    ctx_max_ = ctx_max;
    pp_total_ = pp_processed_ = pp_cache_ = pp_prev_proc_ = 0;
    pp_avg_tps_ = pp_inst_tps_ = pp_prev_ms_ = 0.0;
    pp_prev_t_ = t_start_;
    got_sse_pp_ = false;
    last_prefill_tps_ = last_prefill_tps;
    think_tok_ = gen_tok_ = 0;
    window_.clear();
}

void SpeedState::on_prefill_progress(int total, int processed, int cache, double time_ms, bool from_sse) {
    auto now = Clock::now();
    std::lock_guard<std::mutex> lk(mtx_);
    if (from_sse) got_sse_pp_ = true;
    pp_total_ = std::max(pp_total_, total);
    int proc = std::max(pp_processed_, processed);
    pp_cache_ = std::max(pp_cache_, cache);
    double dt_total = (time_ms > 20.0)
        ? (time_ms / 1000.0)
        : std::max(0.05, std::chrono::duration<double>(now - t_start_).count());
    int new_eval = std::max(0, proc - pp_cache_);
    if (new_eval > 0) pp_avg_tps_ = static_cast<double>(new_eval) / dt_total;
    if (pp_prev_proc_ == 0 && time_ms > 20.0) {
        pp_prev_proc_ = proc;
        pp_prev_ms_ = time_ms;
        pp_prev_t_ = now;
        pp_inst_tps_ = pp_avg_tps_;
    } else {
        int dp = proc - pp_prev_proc_;
        double dt = (time_ms > pp_prev_ms_ && pp_prev_ms_ > 0.0)
            ? ((time_ms - pp_prev_ms_) / 1000.0)
            : std::chrono::duration<double>(now - pp_prev_t_).count();
        if (dp > 0 && dt >= 0.05) {
            pp_inst_tps_ = static_cast<double>(dp) / dt;
            pp_prev_proc_ = proc;
            pp_prev_t_ = now;
            pp_prev_ms_ = time_ms;
        }
    }
    pp_processed_ = proc;
}

void SpeedState::on_token(bool is_think) {
    auto now = Clock::now();
    std::lock_guard<std::mutex> lk(mtx_);
    if (!has_first_tok_) { has_first_tok_ = true; t_first_tok_ = now; }
    if (is_think) { phase_ = "THINK"; ++think_tok_; }
    else { phase_ = "GEN"; ++gen_tok_; }
    window_.push_back(now);
    auto cutoff = now - std::chrono::milliseconds(2000);
    while (!window_.empty() && window_.front() < cutoff) window_.pop_front();
}

void SpeedState::end_turn() {
    std::lock_guard<std::mutex> lk(mtx_);
    active_ = false;
    if (phase_ == "PREFILL" && !has_first_tok_) t_first_tok_ = Clock::now();
}

LiveSnapshot SpeedState::snapshot(bool with_ram) const {
    LiveSnapshot s;
    auto now = Clock::now();
    {
        std::lock_guard<std::mutex> lk(mtx_);
        s.phase = active_ ? phase_ : "IDLE";
        s.est_in_tok = est_in_tok_;
        s.ctx_max = ctx_max_;
        s.pp_total = pp_total_;
        s.pp_processed = pp_processed_;
        s.pp_cache = pp_cache_;
        s.pp_avg_tps = pp_avg_tps_;
        s.pp_inst_tps = pp_inst_tps_;
        s.think_tok = think_tok_;
        s.gen_tok = gen_tok_;
        s.last_prefill_tps = last_prefill_tps_;
        s.got_sse_pp = got_sse_pp_;
        if (t_start_.time_since_epoch().count() > 0) {
            s.elapsed_s = std::max(0.01, std::chrono::duration<double>(now - t_start_).count());
            s.ttft_s = has_first_tok_
                ? std::max(0.01, std::chrono::duration<double>(t_first_tok_ - t_start_).count())
                : s.elapsed_s;
            int tot = think_tok_ + gen_tok_;
            if (has_first_tok_) {
                double dec_s = std::max(0.05, std::chrono::duration<double>(now - t_first_tok_).count());
                s.avg_tps = static_cast<double>(tot) / dec_s;
            }
            auto cutoff = now - std::chrono::milliseconds(2000);
            while (!window_.empty() && window_.front() < cutoff) window_.pop_front();
            s.roll_tps = (window_.size() >= 2)
                ? (static_cast<double>(window_.size()) / std::max(0.25, std::chrono::duration<double>(now - window_.front()).count()))
                : s.avg_tps;
        }
    }
    if (with_ram) s.mem = read_linux_mem_gb();
    return s;
}

bool SpeedState::need_slot_poll(double min_elapsed_s) const {
    std::lock_guard<std::mutex> lk(mtx_);
    if (!active_ || phase_ != "PREFILL" || got_sse_pp_) return false;
    return std::chrono::duration<double>(Clock::now() - t_start_).count() >= min_elapsed_s;
}

} // namespace sai
