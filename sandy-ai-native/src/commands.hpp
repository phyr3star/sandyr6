#pragma once
// Slash-command dispatcher & Tab completion helpers for sandy-ai
#include "session.hpp"

#include <string>
#include <vector>

namespace sai {

struct SlashOutcome {
    enum class Action { Continue, Quit, SendPrompt, ToggleSidebar };
    Action action = Action::Continue;
    std::string prompt;
    bool ask_only = false;
    bool force_write = false;
    std::vector<std::string> explicit_targets;
};

const std::vector<std::string>& slash_command_list();
SlashOutcome execute_slash_command(Session& sess, const std::string& line);
std::string run_shell_capture(const fs::path& cwd, const std::string& cmd, int& exit_code);

} // namespace sai
