#pragma once
// Turn finalization & plain/oneshot mode runner for sandy-ai
#include "diff_writer.hpp"
#include "http_client.hpp"
#include "session.hpp"

#include <string>
#include <vector>

namespace sai {

struct TurnJob {
    std::string prompt;
    bool ask_only = false;
    bool force_write = false;
    bool is_write_prompt = false;
    std::vector<std::string> targets;
};

void finalize_turn(
    Session& sess,
    const TurnJob& job,
    const ChatResult& res,
    int est_in,
    std::vector<PendingEdit>& out_confirm_queue,
    bool plain_mode);

int run_plain_mode(Session& sess, const CliConfig& cfg);

} // namespace sai
