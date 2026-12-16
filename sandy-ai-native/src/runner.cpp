#include "runner.hpp"
#include "commands.hpp"
#include "guard.hpp"
#include "parser.hpp"

#include <atomic>
#include <iostream>

namespace sai {

void finalize_turn(
    Session& sess,
    const TurnJob& job,
    const ChatResult& res,
    int est_in,
    std::vector<PendingEdit>& out_confirm_queue,
    bool plain_mode)
{
    auto snap = sess.speed.snapshot(sess.analytics);
    if (!res.ok) {
        std::string emsg = res.cancelled ? "Stream cancelled by user." : res.error;
        sess.push_log(MsgRole::Error, "error", emsg);
        if (plain_mode) std::cerr << "[error] " << emsg << "\n";
        return;
    }

    bool loop_hit = !res.loop_aborted.empty();
    sess.stats.record_turn(res.timings, snap, loop_hit);
    int tot_ctx = est_in + (res.timings.predicted_n > 0 ? res.timings.predicted_n : (snap.think_tok + snap.gen_tok));
    std::string footer = sess.stats.format_footer(res.timings, snap, tot_ctx, sess.ctx, sess.analytics);
    sess.push_log(MsgRole::Info, "perf", footer);
    if (plain_mode) std::cout << "\n" << footer << "\n";
    sess.last_reply = res.content;

    if (loop_hit) {
        std::string warn = "[LOOP GUARD] Aborted stream: " + res.loop_aborted +
                           " (repeated tail trimmed; NOT added to history; auto-write paused).";
        sess.push_log(MsgRole::Error, "guard", warn);
        if (plain_mode) std::cerr << warn << "\n";
    }

    std::vector<std::string> prep_msgs;
    bool allow_raw = !loop_hit && (job.force_write ||
        (job.is_write_prompt && job.targets.size() == 1 &&
         job.targets[0].size() >= 3 && job.targets[0].substr(job.targets[0].size() - 3) == ".md"));

    int written = 0;
    if (!job.ask_only && !res.content.empty()) {
        auto pending = prepare_edits(sess.root, res.content, job.targets, allow_raw, prep_msgs, sess.max_file_tokens);
        for (const auto& m : prep_msgs) sess.push_log(MsgRole::Info, "edit", m);
        bool direct = (sess.auto_write || job.force_write) && !loop_hit;
        std::vector<UndoEntry> batch;
        for (auto& pe : pending) {
            std::string dtxt;
            for (const auto& dl : pe.diff_lines) dtxt += dl + "\n";
            if (pe.over_budget) {
                dtxt += "WARNING: exceeds configured max-file-tokens (" + std::to_string(sess.max_file_tokens) +
                        " tok; file is ~" + std::to_string(pe.new_tokens) + " tok)!\n";
            }
            sess.push_log(MsgRole::Diff, "diff " + pe.rel_norm + " (" + pe.kind_label + ")", dtxt);
            if (direct) {
                std::string werr;
                if (commit_pending_edit(pe, sess.edit_files, batch, werr)) {
                    ++written;
                    std::string okm = "Wrote " + pe.rel_norm + " (~" + std::to_string(pe.new_tokens) + " tok; /undo reverts).";
                    sess.push_log(MsgRole::Info, "write", okm);
                    if (plain_mode) std::cout << okm << "\n";
                } else {
                    sess.push_log(MsgRole::Error, "write", werr);
                }
            } else {
                out_confirm_queue.push_back(std::move(pe));
            }
        }
        if (!batch.empty()) sess.undo_stack.push_back(std::move(batch));
    }

    if (!loop_hit) {
        sess.history.push_back({"user", job.prompt});
        if (written > 0 && res.content.size() > 1200) {
            sess.history.push_back({"assistant", "[Applied " + std::to_string(written) + " file edit(s); updated file is loaded above.]"});
        } else {
            sess.history.push_back({"assistant", res.content});
        }
    }
}

int run_plain_mode(Session& sess, const CliConfig& cfg) {
    std::string pmsg = sess.probe_endpoint(cfg.model_override.empty());
    std::cout << "sandy-ai (plain) | " << pmsg << "\n";

    auto exec_line = [&](std::string line) -> bool {
        TurnJob job;
        if (!line.empty() && line[0] == '/') {
            auto so = execute_slash_command(sess, line);
            if (so.action == SlashOutcome::Action::Quit) return false;
            if (so.action != SlashOutcome::Action::SendPrompt) {
                if (!sess.transcript.empty()) std::cout << sess.transcript.back().text << "\n";
                return true;
            }
            job.prompt = so.prompt; job.ask_only = so.ask_only;
            job.force_write = so.force_write; job.targets = so.explicit_targets;
            job.is_write_prompt = so.force_write;
        } else {
            job.prompt = line;
            auto [is_w, tgts] = detect_prompt_targets(line, sess.root, sess.edit_files);
            job.is_write_prompt = is_w;
            job.targets = tgts;
        }
        auto msgs = sess.build_messages(job.prompt, job.ask_only, job.is_write_prompt ? job.targets : std::vector<std::string>{});
        int est_in = 0;
        for (const auto& m : msgs) est_in += est_tokens(m.content);
        sess.speed.begin_turn(est_in, sess.ctx, sess.stats.last_prefill_tps);
        LoopGuard guard(sess.loop_guard, sess.max_think);
        std::atomic<bool> cancel{false};
        auto res = http_stream_chat(sess.make_request_opts(), msgs, &sess.speed, &guard, cancel,
            [](bool is_t, const std::string& d) { (is_t ? std::cerr : std::cout) << d << std::flush; });
        sess.speed.end_turn();
        std::vector<PendingEdit> q;
        finalize_turn(sess, job, res, est_in, q, true);
        if (!q.empty()) {
            std::vector<UndoEntry> batch;
            for (const auto& pe : q) {
                for (const auto& dl : pe.diff_lines) std::cout << dl << "\n";
                std::cout << "Apply to " << pe.rel_norm << "? [y/N]: " << std::flush;
                std::string ans;
                if (std::getline(std::cin, ans) && !ans.empty() && (ans[0] == 'y' || ans[0] == 'Y')) {
                    std::string err;
                    if (commit_pending_edit(pe, sess.edit_files, batch, err)) std::cout << "Wrote " << pe.rel_norm << "\n";
                }
            }
            if (!batch.empty()) sess.undo_stack.push_back(std::move(batch));
        }
        return true;
    };

    if (!cfg.oneshot_prompt.empty()) { exec_line(cfg.oneshot_prompt); return 0; }
    std::string line;
    while (true) {
        std::cout << "[" << sess.short_label() << ":" << (sess.ctx / 1024) << "k]> " << std::flush;
        if (!std::getline(std::cin, line)) break;
        if (!line.empty() && !exec_line(line)) break;
    }
    return 0;
}

} // namespace sai
