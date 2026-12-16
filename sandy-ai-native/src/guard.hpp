#pragma once
// Live 4-pattern anti-repetition loop detector & clean tail trimmer
#include <cstddef>
#include <string>
#include <string_view>

namespace sai {

class LoopGuard {
public:
    LoopGuard(bool enabled = true, int max_think_tokens = 1024);

    // Returns non-empty abort reason if a repetition loop or runaway <think> is detected.
    std::string feed(bool is_think, std::string_view chunk);

    const std::string& tripped_reason() const { return tripped_reason_; }
    std::size_t trim_chars() const { return trim_chars_; }

private:
    std::string check_buffer(const std::string& buf, const char* label, std::size_t& out_trim);
    static std::size_t tail_repeat_chars(const std::string& buf, const std::string& target_norm);

    bool enabled_ = true;
    int max_think_tokens_ = 1024;
    std::string tripped_reason_;
    std::size_t trim_chars_ = 0;
    std::string think_buf_;
    std::string content_buf_;
    int think_tok_ = 0;
    int content_tok_ = 0;
};

std::string trim_loop_tail(const std::string& text, std::size_t trim_chars);

} // namespace sai
