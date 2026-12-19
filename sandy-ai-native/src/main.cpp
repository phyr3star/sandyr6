#include "commands.hpp"
#include "diff_writer.hpp"
#include "guard.hpp"
#include "http_client.hpp"
#include "parser.hpp"
#include "paths.hpp"
#include "runner.hpp"
#include "session.hpp"
#include "tui.hpp"

#include <atomic>
#include <cctype>
#include <chrono>
#include <iostream>
#include <thread>

int main(int argc, char** argv) {
    sai::CliConfig cfg;
    std::string err;
    if (!sai::parse_cli_args(argc, argv, cfg, err)) {
        std::cerr << "Error: " << err << "\n";
        sai::print_cli_usage();
        return 1;
    }
    if (cfg.show_help) { sai::print_cli_usage(); return 0; }

    sai::Session sess(cfg);
    if (cfg.plain) return sai::run_plain_mode(sess, cfg);

    sai::NativeTui tui;
    if (!tui.enter_raw_mode()) return sai::run_plain_mode(sess, cfg);

    std::string pmsg = sess.probe_endpoint(cfg.model_override.empty());
    sess.push_log(pmsg.find("Connected") == 0 ? sai::MsgRole::Info : sai::MsgRole::Error, "conn", pmsg);

    std::atomic<bool> busy{false};
    std::atomic<bool> cancel_flag{false};
    std::atomic<bool> worker_done{false};
    std::thread worker;
    sai::TurnJob active_job;
    sai::ChatResult worker_res;
    int active_est_in = 0;
    std::vector<sai::PendingEdit> confirm_queue;
    std::vector<sai::UndoEntry> confirm_batch;
    bool slots_disabled = false;
    auto last_slot_t = sai::Clock::now();
    bool quit_req = false;

    while (!quit_req) {
        if (busy.load() && sess.analytics && sess.supports_llamacpp_slots() && !slots_disabled && sess.speed.need_slot_poll(1.2)) {
            auto now = sai::Clock::now();
            if (std::chrono::duration<double>(now - last_slot_t).count() >= 1.0) {
                last_slot_t = now;
                auto sp = sai::probe_slot_progress(sess.url, sess.api_key);
                if (!sp.supported) slots_disabled = true;
                else if (sp.has_data) sess.speed.on_prefill_progress(sp.total, sp.processed, sp.cache, sp.time_ms, false);
            }
        }

        if (worker_done.load()) {
            if (worker.joinable()) worker.join();
            worker_done.store(false);
            busy.store(false);
            sai::finalize_turn(sess, active_job, worker_res, active_est_in, confirm_queue, false);
        }

        std::string cprompt;
        if (!confirm_queue.empty()) {
            const auto& pe = confirm_queue.front();
            cprompt = "Apply " + pe.kind_label + " to " + pe.rel_norm + " (~" + std::to_string(pe.new_tokens) + " tok)? [y]es / [n]o / [a]ll";
        }
        tui.render(sess, busy.load(), cprompt);

        sai::KeyEvent ev = tui.poll_key(busy.load() ? 80 : 150);
        if (ev.kind == sai::KeyKind::None) continue;

        if (!confirm_queue.empty()) {
            char ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ev.ch)));
            if (ch == 'y' || ch == 'a') {
                std::size_t count = (ch == 'a') ? confirm_queue.size() : 1;
                for (std::size_t k = 0; k < count; ++k) {
                    std::string werr;
                    if (sai::commit_pending_edit(confirm_queue[k], sess.edit_files, confirm_batch, werr)) {
                        sess.push_log(sai::MsgRole::Info, "write", "Wrote " + confirm_queue[k].rel_norm + " (/undo reverts).");
                    } else {
                        sess.push_log(sai::MsgRole::Error, "write", werr);
                    }
                }
                confirm_queue.erase(confirm_queue.begin(), confirm_queue.begin() + static_cast<std::ptrdiff_t>(count));
                if (confirm_queue.empty() && !confirm_batch.empty()) {
                    sess.undo_stack.push_back(std::move(confirm_batch));
                    confirm_batch.clear();
                    tui.completer.invalidate_cache();
                }
            } else if (ch == 'n' || ev.kind == sai::KeyKind::Esc) {
                sess.push_log(sai::MsgRole::Info, "skip", "Skipped " + confirm_queue.front().rel_norm);
                confirm_queue.erase(confirm_queue.begin());
                if (confirm_queue.empty() && !confirm_batch.empty()) {
                    sess.undo_stack.push_back(std::move(confirm_batch));
                    confirm_batch.clear();
                    tui.completer.invalidate_cache();
                }
            }
            continue;
        }

        if (tui.handle_input_key(ev, sess, busy.load(), cancel_flag, quit_req)) {
            std::string line = tui.input_buf;
            tui.input_buf.clear();
            tui.cursor_pos = 0;

            sai::TurnJob job;
            if (!line.empty() && line[0] == '/') {
                auto so = sai::execute_slash_command(sess, line);
                tui.completer.invalidate_cache();
                if (so.action == sai::SlashOutcome::Action::Quit) { quit_req = true; continue; }
                if (so.action == sai::SlashOutcome::Action::ToggleSidebar) { tui.show_sidebar = !tui.show_sidebar; continue; }
                if (so.action != sai::SlashOutcome::Action::SendPrompt) continue;
                job.prompt = so.prompt; job.ask_only = so.ask_only;
                job.force_write = so.force_write; job.targets = so.explicit_targets;
                job.is_write_prompt = so.force_write;
            } else {
                job.prompt = line;
                auto [is_w, tgts] = sai::detect_prompt_targets(line, sess.root, sess.edit_files);
                job.is_write_prompt = is_w;
                job.targets = tgts;
            }

            sess.push_log(sai::MsgRole::User, "you", job.prompt);
            auto msgs = sess.build_messages(job.prompt, job.ask_only, job.is_write_prompt ? job.targets : std::vector<std::string>{});
            active_est_in = 0;
            for (const auto& m : msgs) active_est_in += sai::est_tokens(m.content);
            active_job = job;
            slots_disabled = false;
            cancel_flag.store(false);
            busy.store(true);
            worker_done.store(false);
            sess.speed.begin_turn(active_est_in, sess.ctx, sess.stats.last_prefill_tps);

            auto opts = sess.make_request_opts();
            bool lg = sess.loop_guard;
            int mt = sess.max_think;
            worker = std::thread([&, opts, msgs, lg, mt]() {
                sai::LoopGuard guard(lg, mt);
                worker_res = sai::http_stream_chat(opts, msgs, &sess.speed, &guard, cancel_flag,
                    [&](bool is_t, const std::string& d) { sess.append_streaming(is_t, d); });
                sess.speed.end_turn();
                worker_done.store(true);
            });
        }
    }

    cancel_flag.store(true);
    if (worker.joinable()) worker.join();
    tui.leave_raw_mode();
    return 0;
}
