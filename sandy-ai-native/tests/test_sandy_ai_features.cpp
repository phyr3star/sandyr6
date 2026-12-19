#include "commands.hpp"
#include "config_ini.hpp"
#include "paths.hpp"
#include "session.hpp"
#include "session_dump.hpp"
#include "tui_complete.hpp"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <unistd.h>

#define CHECK(expr) do { if (!(expr)) { std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "]: " #expr "\n"; std::exit(1); } } while (0)

namespace {

void write_txt(const sai::fs::path& p, const std::string& content) {
    std::error_code ec;
    sai::fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << content;
}

void test_ini_config_and_agnostic_session() {
    std::error_code ec;
    sai::fs::path tmp = sai::fs::temp_directory_path(ec) / ("sandy_ai_feat_" + std::to_string(::getpid()));
    sai::fs::remove_all(tmp, ec);
    write_txt(tmp / "AGENTS.md", "# Repo Rules\nAlways write unit tests.\n");
    write_txt(tmp / "src/math_engine.cpp", "int add(int a, int b) { return a + b; }\n");
    write_txt(tmp / "src/server_api.py", "def health(): return True\n");
    write_txt(tmp / ".sandy-ai.conf",
        "[defaults]\n"
        "profile = ollama\n"
        "check_cmd = echo check_ok\n"
        "max_file_tokens = 4000\n\n"
        "[profile.ollama]\n"
        "url = http://127.0.0.1:11434/v1\n"
        "model = qwen2.5-coder:7b\n"
        "ctx = 32768\n"
        "backend = openai\n\n"
        "[profile.local-llama]\n"
        "url = http://127.0.0.1:8080/v1\n"
        "ctx = 16384\n"
        "backend = llamacpp\n");

    sai::CliConfig cfg;
    cfg.root_override = tmp.string();
    sai::Session sess(cfg);
    CHECK(sess.profile_name == "ollama");
    CHECK(sess.url == "http://127.0.0.1:11434/v1" && sess.model == "qwen2.5-coder:7b");
    CHECK(sess.ctx == 32768 && sess.resolved_backend == sai::BackendMode::OpenAI);
    CHECK(sess.max_file_tokens == 4000 && sess.check_cmd == "echo check_ok");
    CHECK(sess.context_maps.size() == 1 && sess.context_maps[0] == "AGENTS.md");
    CHECK(sess.build_system_prompt().find("Always write unit tests.") != std::string::npos);

    // Slash commands: /model, /ctx, /backend, /check
    CHECK(sai::execute_slash_command(sess, "/model deepseek-r1:8b").action == sai::SlashOutcome::Action::Continue);
    CHECK(sess.model == "deepseek-r1:8b");
    CHECK(sai::execute_slash_command(sess, "/ctx 65536").action == sai::SlashOutcome::Action::Continue);
    CHECK(sess.ctx == 65536);
    CHECK(sai::execute_slash_command(sess, "/backend llamacpp").action == sai::SlashOutcome::Action::Continue);
    CHECK(sess.resolved_backend == sai::BackendMode::LlamaCpp);
    CHECK(sai::execute_slash_command(sess, "/check").action == sai::SlashOutcome::Action::Continue);
    CHECK(sess.last_cmd_output.find("check_ok") != std::string::npos);

    // Session dump + sandboxing + auto .txt
    sess.edit_files.push_back("src/math_engine.cpp");
    sess.push_log(sai::MsgRole::User, "you", "Explain add()");
    sess.history.push_back({"user", "Explain add()"});
    std::string msg;
    CHECK(sai::dump_session_to_txt(sess, "dumps/session_test.txt", msg));
    std::string dtxt = sai::read_file_text(tmp / "dumps/session_test.txt");
    CHECK(dtxt.find("SANDY-AI — FULL SESSION DUMP") != std::string::npos);
    CHECK(dtxt.find("AGENTS.md") != std::string::npos && dtxt.find("[E] src/math_engine.cpp") != std::string::npos);
    CHECK(dtxt.find("Explain add()") != std::string::npos && dtxt.find("check_ok") != std::string::npos);
    CHECK(!sai::dump_session_to_txt(sess, "../escape.txt", msg));
    CHECK(sai::execute_slash_command(sess, "/dump dumps/auto_ext").action == sai::SlashOutcome::Action::Continue);
    CHECK(sai::fs::is_regular_file(tmp / "dumps/auto_ext.txt"));

    // VisualCompleter: commands, profiles, models, backends, loaded files, fuzzy paths
    sai::VisualCompleter vc;
    sai::CompletionContext cctx{{"src/math_engine.cpp"}, sess.profile_names(), {"qwen2.5-coder:7b", "llama-3.2-3b"}};

    std::string buf = "/pr";
    std::size_t cur = buf.size();
    vc.update(tmp, buf, cur, false, cctx);
    CHECK(vc.is_open() && vc.items()[0].text == "/profile");
    CHECK(vc.accept(buf, cur) && buf == "/profile ");

    vc.update(tmp, buf, cur, false, cctx);
    CHECK(vc.is_open() && vc.items().size() >= 2);

    buf = "/model qwen"; cur = buf.size();
    vc.update(tmp, buf, cur, false, cctx);
    CHECK(vc.is_open() && vc.items()[0].text == "qwen2.5-coder:7b");

    buf = "/backend l"; cur = buf.size();
    vc.update(tmp, buf, cur, false, cctx);
    CHECK(vc.is_open() && vc.items()[0].text == "llamacpp");

    buf = "/add math_eng"; cur = buf.size();
    vc.update(tmp, buf, cur, false, cctx);
    CHECK(vc.is_open() && vc.items()[0].text == "src/math_engine.cpp");
    auto lines = vc.render_popup_lines(64, 5);
    CHECK(lines.size() >= 3 && lines.front().find("Filepath Autocomplete") != std::string::npos);

    buf = "/drop "; cur = buf.size();
    vc.update(tmp, buf, cur, false, cctx);
    CHECK(vc.is_open() && vc.items().size() == 1 && vc.items()[0].meta == "loaded");

    sai::fs::remove_all(tmp, ec);
    std::cout << "  [PASS] INI profiles, agnostic session, /dump & visual autocomplete\n";
}

} // namespace

int run_feature_tests() {
    test_ini_config_and_agnostic_session();
    return 0;
}
