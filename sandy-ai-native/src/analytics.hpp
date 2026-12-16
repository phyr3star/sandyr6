#pragma once
// Ultra-low-overhead live prefill/think/decode telemetry & Linux RAM reader
#include <chrono>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace sai {

using Clock = std::chrono::steady_clock;

struct MemInfo {
    bool valid = false;
    double used_gb = 0.0;
    double total_gb = 0.0;
};

struct ServerTimings {
    int cache_n = 0;
    int prompt_n = 0;
    int predicted_n = 0;
    double prompt_per_second = 0.0;
    double predicted_per_second = 0.0;
    bool has_server_timings = false;
};

struct LiveSnapshot {
    std::string phase = "IDLE";
    int est_in_tok = 0;
    int ctx_max = 8192;
    int pp_total = 0;
    int pp_processed = 0;
    int pp_cache = 0;
    double pp_avg_tps = 0.0;
    double pp_inst_tps = 0.0;
    double roll_tps = 0.0;
    double avg_tps = 0.0;
    double ttft_s = 0.0;
    double elapsed_s = 0.0;
    int think_tok = 0;
    int gen_tok = 0;
    double last_prefill_tps = 0.0;
    bool got_sse_pp = false;
    MemInfo mem;
};

MemInfo read_linux_mem_gb(double ttl_s = 2.5);

class SpeedState {
public:
    void begin_turn(int est_in_tok, int ctx_max, double last_prefill_tps);
    void on_prefill_progress(int total, int processed, int cache, double time_ms, bool from_sse);
    void on_token(bool is_think);
    void end_turn();

    LiveSnapshot snapshot(bool with_ram = true) const;
    bool need_slot_poll(double now_s) const;

private:
    mutable std::mutex mtx_;
    bool active_ = false;
    Clock::time_point t_start_{};
    bool has_first_tok_ = false;
    Clock::time_point t_first_tok_{};
    std::string phase_ = "IDLE";
    int est_in_tok_ = 0;
    int ctx_max_ = 8192;
    int pp_total_ = 0;
    int pp_processed_ = 0;
    int pp_cache_ = 0;
    double pp_avg_tps_ = 0.0;
    double pp_inst_tps_ = 0.0;
    int pp_prev_proc_ = 0;
    double pp_prev_ms_ = 0.0;
    Clock::time_point pp_prev_t_{};
    bool got_sse_pp_ = false;
    double last_prefill_tps_ = 0.0;
    int think_tok_ = 0;
    int gen_tok_ = 0;
    mutable std::deque<Clock::time_point> window_;
};

struct SessionAnalytics {
    int turns = 0;
    int64_t total_prompt_tok = 0;
    int64_t total_cache_tok = 0;
    int64_t total_gen_tok = 0;
    double last_prefill_tps = 0.0;
    double sum_prefill_tps = 0.0;
    int n_prefill = 0;
    double peak_prefill_tps = 0.0;
    double sum_decode_tps = 0.0;
    int n_decode = 0;
    double peak_decode_tps = 0.0;
    int loop_aborts = 0;

    void record_turn(const ServerTimings& t, const LiveSnapshot& snap, bool loop_aborted);
    std::string format_footer(const ServerTimings& t, const LiveSnapshot& snap, int ctx_used, int ctx_max, bool with_ram) const;
    std::vector<std::string> format_dashboard(int ctx_used, int ctx_max, const std::string& lane, const std::string& model) const;
};

std::string format_live_status_line(const LiveSnapshot& s, const std::string& lane_tag, bool auto_write, bool analytics, int max_cols);

} // namespace sai
