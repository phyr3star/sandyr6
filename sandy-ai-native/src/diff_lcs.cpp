#include "diff_writer.hpp"

#include <algorithm>
#include <sstream>

namespace sai {
namespace {

std::vector<std::string> split_lines_no_nl(const std::string& s) {
    std::vector<std::string> out;
    std::size_t pos = 0;
    while (pos < s.size()) {
        std::size_t nl = s.find('\n', pos);
        if (nl == std::string::npos) { out.push_back(s.substr(pos)); break; }
        std::string ln = s.substr(pos, nl - pos);
        if (!ln.empty() && ln.back() == '\r') ln.pop_back();
        out.push_back(std::move(ln));
        pos = nl + 1;
    }
    return out;
}

} // namespace

std::vector<std::string> make_unified_diff(
    const std::string& old_text, const std::string& new_text, const std::string& rel, int max_lines)
{
    auto a = split_lines_no_nl(old_text);
    auto b = split_lines_no_nl(new_text);
    std::vector<std::string> out;
    out.push_back("--- a/" + rel);
    out.push_back("+++ b/" + rel);

    std::size_t pref = 0;
    while (pref < a.size() && pref < b.size() && a[pref] == b[pref]) ++pref;
    std::size_t suff = 0;
    while (suff < a.size() - pref && suff < b.size() - pref &&
           a[a.size() - 1 - suff] == b[b.size() - 1 - suff]) ++suff;
    std::size_t na = a.size() - pref - suff;
    std::size_t nb = b.size() - pref - suff;
    if (na == 0 && nb == 0) return {};

    struct Op { char ch; std::string line; };
    std::vector<Op> ops;
    if (na * nb <= 160000) {
        std::vector<int> dp((na + 1) * (nb + 1), 0);
        auto at = [&](std::size_t i, std::size_t j) -> int& { return dp[i * (nb + 1) + j]; };
        for (std::size_t i = na; i > 0; --i) {
            for (std::size_t j = nb; j > 0; --j) {
                if (a[pref + i - 1] == b[pref + j - 1]) at(i - 1, j - 1) = at(i, j) + 1;
                else at(i - 1, j - 1) = std::max(at(i, j - 1), at(i - 1, j));
            }
        }
        std::size_t i = 0, j = 0;
        while (i < na && j < nb) {
            if (a[pref + i] == b[pref + j]) { ops.push_back({' ', a[pref + i]}); ++i; ++j; }
            else if (at(i + 1, j) >= at(i, j + 1)) { ops.push_back({'-', a[pref + i]}); ++i; }
            else { ops.push_back({'+', b[pref + j]}); ++j; }
        }
        while (i < na) { ops.push_back({'-', a[pref + i]}); ++i; }
        while (j < nb) { ops.push_back({'+', b[pref + j]}); ++j; }
    } else {
        for (std::size_t i = 0; i < na; ++i) ops.push_back({'-', a[pref + i]});
        for (std::size_t j = 0; j < nb; ++j) ops.push_back({'+', b[pref + j]});
    }

    std::ostringstream hdr;
    hdr << "@@ -" << (pref + 1) << "," << na << " +" << (pref + 1) << "," << nb << " @@";
    out.push_back(hdr.str());
    for (std::size_t c = (pref > 2 ? pref - 2 : 0); c < pref; ++c) out.push_back(" " + a[c]);
    for (const auto& op : ops) {
        if (static_cast<int>(out.size()) >= max_lines) { out.push_back("... (diff truncated)"); return out; }
        out.push_back(std::string(1, op.ch) + op.line);
    }
    for (std::size_t c = 0; c < std::min<std::size_t>(2, suff); ++c) out.push_back(" " + a[a.size() - suff + c]);
    return out;
}

} // namespace sai
