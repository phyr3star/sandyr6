#include "analytics.hpp"
#include "diff_writer.hpp"
#include "guard.hpp"
#include "json_mini.hpp"
#include "parser.hpp"
#include "paths.hpp"

#include <cstdlib>
#include <iostream>
#include <unistd.h>

#define CHECK(expr) do { if (!(expr)) { std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "]: " #expr "\n"; std::exit(1); } } while (0)

int run_http_sse_tests();
int run_feature_tests();

namespace {

void test_json_roundtrip() {
    sai::Json j;
    CHECK(sai::parse_json(R"({"id":"qwen2.5-coder:7b","n":42,"ok":true,"arr":[1,2],"esc":"a\nb\"c"})", j));
    CHECK(j.str_or("id") == "qwen2.5-coder:7b");
    CHECK(j.int_or("n") == 42);
    CHECK(j.bool_or("ok"));
    CHECK(j.str_or("esc") == "a\nb\"c");
    CHECK(sai::json_escape("a\n\"b\\c") == "a\\n\\\"b\\\\c");
    std::cout << "  [PASS] JSON parser & escaper\n";
}

void test_md_parser_matrix() {
    const std::string md_body =
        "# Architecture Notes\n\n"
        "| File | Role |\n|---|---|\n| `math_vec.cpp` | Mat4 |\n\n"
        "```cpp\nfloat dot(float a, float b) { return a * b; }\n```\n\n"
        "```bash\ncmake --build build -j4\n```\n";

    auto ea = sai::parse_edits("<<<FILE notes/t.md>>>\n" + md_body + "<<<END>>>");
    CHECK(ea.size() == 1 && ea[0].content == md_body);

    auto eb = sai::parse_edits("<<<FILE notes/t.md>>>\n```markdown\n" + md_body + "```\n<<<END>>>");
    CHECK(eb.size() == 1 && eb[0].content == md_body);

    auto ec = sai::parse_edits("<<<FILE notes/t.md>>>\n````markdown\n" + md_body + "````\n<<<END>>>");
    CHECK(ec.size() == 1 && ec[0].content == md_body);

    auto ed = sai::parse_edits("<<<FILE notes/t.md>>>\n" + md_body);
    CHECK(ed.size() == 1 && ed[0].content == md_body);

    auto ee = sai::parse_edits("<<<REPLACE notes/t.md>>>\n<<<SEARCH>>>\nMat4\n<<<WITH>>>\nMatrix4\n<<<END>>>");
    CHECK(ee.size() == 1 && ee[0].kind == sai::EditOp::Kind::Replace && ee[0].content == "Matrix4\n");

    auto ef = sai::parse_edits("Here:\n\n**notes/t.md**:\n```markdown\n" + md_body + "```\n");
    CHECK(ef.size() == 1 && ef[0].rel_path == "notes/t.md" && ef[0].content == md_body);

    auto eg = sai::parse_edits("```markdown:notes/t.md\n" + md_body + "```\n");
    CHECK(eg.size() == 1 && eg[0].rel_path == "notes/t.md" && eg[0].content == md_body);

    std::string raw_h = "# Notes\n\n```cpp\nint x = 1;\n```\n\nFooter text.\n";
    auto eh = sai::parse_edits(raw_h, {"notes/t.md"}, true);
    CHECK(eh.size() == 1 && eh[0].content.find("# Notes") != std::string::npos &&
          eh[0].content.find("Footer text.") != std::string::npos);

    CHECK(sai::safe_fence("# Doc\n````md\n```cpp\n```\n````\n") == "`````");

    auto ej = sai::parse_edits("### notes/t.md\n~~~markdown\n" + md_body + "~~~\n");
    CHECK(ej.size() == 1 && ej[0].content == md_body);

    std::string rk = "Sure:\n\n```markdown\n# Wrapped\n\n```cpp\nint y=2;\n```\n```\n";
    auto ek = sai::parse_edits(rk, {"notes/t.md"}, true);
    CHECK(ek.size() == 1 && ek[0].content.rfind("# Wrapped", 0) == 0 && ek[0].content.find("int y=2;") != std::string::npos);

    std::cout << "  [PASS] 3-Tier .md parser matrix (cases A-K)\n";
}

void test_loop_guard() {
    sai::LoopGuard g1(true, 1024);
    std::string buf = "Intro.\n";
    g1.feed(false, buf);
    std::string tripped;
    for (int i = 0; i < 8; ++i) {
        std::string c = "Keep functions small and testable. ";
        buf += c;
        tripped = g1.feed(false, c);
        if (!tripped.empty()) break;
    }
    CHECK(!tripped.empty());
    std::string trimmed = sai::trim_loop_tail(buf, g1.trim_chars());
    std::size_t first = trimmed.find("Keep functions small and testable.");
    CHECK(first != std::string::npos && trimmed.find("Keep functions small and testable.", first + 1) == std::string::npos);

    sai::LoopGuard g2(true, 1024);
    tripped.clear();
    for (int i = 1; i <= 10; ++i) {
        tripped = g2.feed(false, std::to_string(i) + ". Check compiler flags in CMakeLists.txt.\n");
        if (!tripped.empty()) break;
    }
    CHECK(!tripped.empty());

    sai::LoopGuard g3(true, 1024);
    tripped.clear();
    for (int i = 0; i < 8; ++i) {
        tripped = g3.feed(false, "- Inspect build configuration\n  - Verify test suite passes\n");
        if (!tripped.empty()) break;
    }
    CHECK(!tripped.empty());

    sai::LoopGuard g4(true, 12);
    tripped.clear();
    for (int i = 0; i < 20; ++i) {
        tripped = g4.feed(true, "thought_" + std::to_string(i) + " ");
        if (!tripped.empty()) break;
    }
    CHECK(tripped.find("runaway <think>") != std::string::npos);

    // Zero false positives on realistic multi-function source code
    std::string sample;
    for (int i = 0; i < 40; ++i) {
        sample += "int compute_step_" + std::to_string(i) + "(int a, int b) {\n"
                  "    int acc = a * " + std::to_string(i + 3) + " + b;\n"
                  "    return (acc ^ (b >> 1)) + " + std::to_string(i * 7) + ";\n}\n\n";
    }
    sai::LoopGuard g5(true, 1024);
    for (std::size_t i = 0; i < sample.size(); i += 8) {
        CHECK(g5.feed(false, std::string_view(sample).substr(i, std::min<std::size_t>(8, sample.size() - i))).empty());
    }
    std::cout << "  [PASS] 4-pattern LoopGuard + zero false positives on source code\n";
}

void test_paths_and_writer_undo() {
    std::error_code ec;
    sai::fs::path tmp = sai::fs::temp_directory_path(ec) / ("sandy_ai_ws_" + std::to_string(::getpid()));
    sai::fs::remove_all(tmp, ec);
    sai::fs::create_directories(tmp / "notes", ec);

    CHECK(!sai::resolve_repo_path(tmp, "../outside_sandbox.txt", false).has_value());
    auto [is_w, tgts] = sai::detect_prompt_targets("write a summary to notes/summary.md", tmp, {});
    CHECK(is_w && tgts.size() == 1 && tgts[0] == "notes/summary.md");

    std::vector<std::string> edit_files, prep_msgs;
    std::vector<std::vector<sai::UndoEntry>> undo_stack;
    auto pending = sai::prepare_edits(tmp, "# Summary\n\n```cpp\nint a = 1;\n```\n", tgts, true, prep_msgs, 0);
    CHECK(pending.size() == 1 && !pending[0].diff_lines.empty() && !pending[0].over_budget);
    std::vector<sai::UndoEntry> batch;
    std::string err;
    CHECK(sai::commit_pending_edit(pending[0], edit_files, batch, err));
    undo_stack.push_back(std::move(batch));
    CHECK(sai::fs::is_regular_file(tmp / "notes/summary.md"));

    auto umsgs = sai::undo_last_batch(tmp, undo_stack);
    CHECK(!umsgs.empty() && !sai::fs::exists(tmp / "notes/summary.md"));
    sai::fs::remove_all(tmp, ec);
    std::cout << "  [PASS] Path sandboxing, diff writer & /undo stack\n";
}

} // namespace

int main() {
    std::cout << "Running project- & model-agnostic sandy-ai unit tests...\n";
    test_json_roundtrip();
    test_md_parser_matrix();
    test_loop_guard();
    test_paths_and_writer_undo();
    CHECK(run_http_sse_tests() == 0);
    CHECK(run_feature_tests() == 0);
    std::cout << "ALL SANDY-AI NATIVE TESTS PASSED!\n";
    return 0;
}
