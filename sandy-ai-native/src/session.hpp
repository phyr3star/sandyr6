#pragma once
// Project- & model-agnostic session state, context builder & profile switcher
#include "analytics.hpp"
#include "config_ini.hpp"
#include "diff_writer.hpp"
#include "http_client.hpp"
#include "paths.hpp"

#include <mutex>
#include <string>
#include <vector>

namespace sai {

enum class MsgRole { User, Assistant, Think, System, Diff, Error, Info };

struct TranscriptEntry {
    MsgRole role = MsgRole::Info;
    std::string header;
    std::string text;
};

struct ContextBreakdown {
    int total = 0;
    int sys_maps = 0;
    int files = 0;
    int history = 0;
};

class Session {
public:
    explicit Session(const CliConfig& cfg);

    fs::path root;
    LoadedConfig config;
    std::string profile_name = "default";
    std::string url;
    std::string model;
    std::string api_key;
    BackendMode backend_pref = BackendMode::Auto;
    BackendMode resolved_backend = BackendMode::OpenAI;
    bool ctx_explicit = false;
    int ctx = 16384;
    double temp = 0.20;
    int max_tokens = 3072;
    int max_think = 1024;
    int timeout_s = 900;
    int max_file_tokens = 0;
    bool stream = true;
    bool auto_write = false;
    bool use_dry = true;
    bool loop_guard = true;
    bool analytics = true;

    std::string system_prompt_file;
    std::string check_cmd;
    std::vector<std::string> context_maps;
    std::vector<std::string> available_models;

    std::vector<std::string> read_files;
    std::vector<std::string> edit_files;
    std::vector<ChatMessage> history;
    std::vector<std::vector<UndoEntry>> undo_stack;
    std::string last_reply;
    std::string last_cmd_output;
    SessionAnalytics stats;
    SpeedState speed;

    mutable std::mutex transcript_mtx;
    std::vector<TranscriptEntry> transcript;

    void push_log(MsgRole role, const std::string& header, const std::string& text);
    void append_streaming(bool is_think, const std::string& delta);

    std::string short_label() const;
    bool supports_llamacpp_slots() const { return resolved_backend == BackendMode::LlamaCpp; }

    std::string probe_endpoint(bool update_model_if_empty = true);
    std::string switch_profile(const std::string& name);
    std::string switch_url(const std::string& new_url);
    std::string add_context_map(const std::string& rel);
    std::string add_file_path(const std::string& rel, bool readonly, bool allow_create = false);
    std::vector<std::string> profile_names() const;

    std::string build_system_prompt() const;
    std::string build_files_block() const;
    std::vector<ChatMessage> build_messages(
        const std::string& user_prompt,
        bool ask_only = false,
        const std::vector<std::string>& target_hint = {}) const;
    ContextBreakdown context_usage() const;
    ChatRequestOpts make_request_opts() const;
};

} // namespace sai
