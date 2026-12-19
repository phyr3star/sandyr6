#include "paths.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>
#include <sstream>

namespace sai {
namespace {

std::string to_lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string strip_quotes(std::string_view s) {
    std::size_t a = 0, b = s.size();
    auto is_trim = [](char c) {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '`' || c == '"' || c == '\'';
    };
    while (a < b && is_trim(s[a])) ++a;
    while (b > a && is_trim(s[b - 1])) --b;
    return std::string(s.substr(a, b - a));
}

bool should_skip_dir(const std::string& name) {
    static const std::set<std::string> kSkip = {
        ".git", "node_modules", "target", "build", "build-host", "dist",
        ".venv", "venv", "__pycache__", ".gradle", ".cxx", ".kotlin",
        ".cache", ".idea", ".vscode", ".next"
    };
    return kSkip.count(name) > 0;
}

} // namespace

fs::path detect_repo_root(const std::string& explicit_root) {
    std::error_code ec;
    if (!explicit_root.empty()) {
        fs::path p(explicit_root);
        if (fs::is_directory(p, ec)) return fs::weakly_canonical(p, ec);
    }
    fs::path cur = fs::current_path(ec);
    for (fs::path p = cur; !p.empty(); p = p.parent_path()) {
        if (fs::exists(p / ".git", ec)) return fs::weakly_canonical(p, ec);
        if (p == p.parent_path()) break;
    }
    return fs::weakly_canonical(cur, ec);
}

std::vector<std::string> auto_discover_context_maps(const fs::path& root) {
    static const char* kCandidates[] = {
        ".sandy-ai.md", "AGENTS.md", "CLAUDE.md", "AI_MAP.md", "docs/AI_MAP.md"
    };
    std::error_code ec;
    for (const char* rel : kCandidates) {
        if (fs::is_regular_file(root / rel, ec)) return {rel};
    }
    return {};
}

int est_tokens(std::string_view text) {
    return static_cast<int>(static_cast<double>(text.size()) / kBytesPerToken);
}

bool is_in_repo(const fs::path& root, const fs::path& p) {
    std::error_code ec;
    fs::path nr = fs::weakly_canonical(root, ec);
    fs::path np = fs::weakly_canonical(p, ec);
    if (ec) return false;
    auto rit = nr.begin(), pit = np.begin();
    for (; rit != nr.end(); ++rit, ++pit) {
        if (pit == np.end() || *rit != *pit) return false;
    }
    return true;
}

std::optional<fs::path> resolve_repo_path(const fs::path& root, std::string_view rel, bool must_exist) {
    std::string s = strip_quotes(rel);
    if (s.empty()) return std::nullopt;
    std::error_code ec;
    std::vector<fs::path> cands;
    fs::path raw(s);
    if (raw.is_absolute()) {
        cands.push_back(fs::weakly_canonical(raw, ec));
    } else {
        fs::path from_root = fs::weakly_canonical(root / raw, ec);
        cands.push_back(from_root);
        // Only fall back to CWD if path did not explicitly attempt parent traversal out of root
        if (s.rfind("..", 0) != 0) {
            cands.push_back(fs::weakly_canonical(fs::current_path(ec) / raw, ec));
        }
        std::string prefix = root.filename().string() + "/";
        if (s.rfind(prefix, 0) == 0) cands.push_back(fs::weakly_canonical(root / s.substr(prefix.size()), ec));
    }
    std::vector<fs::path> valid;
    for (const auto& c : cands) {
        if (!c.empty() && is_in_repo(root, c)) valid.push_back(c);
    }
    for (const auto& c : valid) {
        if (fs::is_regular_file(c, ec)) return c;
    }
    if (must_exist) return std::nullopt;
    return valid.empty() ? std::nullopt : std::optional<fs::path>(valid.front());
}

std::vector<std::string> search_repo_files(const fs::path& root, std::string_view query) {
    std::string q = to_lower(strip_quotes(query));
    if (q.empty()) return {};
    std::vector<std::string> exact, substr;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
        if (ec) { ec.clear(); continue; }
        const fs::path& p = it->path();
        if (it->is_directory(ec)) {
            if (should_skip_dir(p.filename().string())) it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        std::string rel = fs::relative(p, root, ec).generic_string();
        std::string fn = to_lower(p.filename().string());
        if (fn == q) exact.push_back(rel);
        else if (to_lower(rel).find(q) != std::string::npos) substr.push_back(rel);
    }
    std::sort(exact.begin(), exact.end());
    std::sort(substr.begin(), substr.end());
    return exact.empty() ? substr : exact;
}

std::string read_file_text(const fs::path& p, bool* ok) {
    std::ifstream f(p, std::ios::binary);
    if (!f.is_open()) { if (ok) *ok = false; return {}; }
    std::ostringstream ss;
    ss << f.rdbuf();
    if (ok) *ok = true;
    return ss.str();
}

} // namespace sai
