#pragma once
// Full session state, transcript, history & analytics dump to a plain .txt file
#include "session.hpp"

#include <string>

namespace sai {

// Dump complete session snapshot to a .txt file inside the repo.
// If path_arg is empty, writes to sandy-ai/session-YYYYMMDD-HHMMSS.txt.
bool dump_session_to_txt(const Session& sess, const std::string& path_arg, std::string& out_msg);

} // namespace sai
