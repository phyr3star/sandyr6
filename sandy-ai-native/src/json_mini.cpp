#include "json_mini.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace sai {
namespace {

struct Parser {
    std::string_view s;
    std::size_t i = 0;

    void skip_ws() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
    }

    bool consume(char c) {
        skip_ws();
        if (i < s.size() && s[i] == c) {
            ++i;
            return true;
        }
        return false;
    }

    static void append_utf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7Fu) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FFu) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0xFFFFu) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }

    bool read_hex4(uint32_t& val) {
        if (i + 4 > s.size()) return false;
        val = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s[i++];
            val <<= 4;
            if (c >= '0' && c <= '9') val |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') val |= static_cast<uint32_t>(10 + c - 'a');
            else if (c >= 'A' && c <= 'F') val |= static_cast<uint32_t>(10 + c - 'A');
            else return false;
        }
        return true;
    }

    bool parse_string(std::string& out) {
        if (!consume('"')) return false;
        out.clear();
        while (i < s.size()) {
            char c = s[i++];
            if (c == '"') return true;
            if (c == '\\') {
                if (i >= s.size()) return false;
                char e = s[i++];
                switch (e) {
                    case '"': case '\\': case '/': out.push_back(e); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        uint32_t cp = 0;
                        if (!read_hex4(cp)) return false;
                        if (cp >= 0xD800u && cp <= 0xDBFFu && i + 2 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                            i += 2;
                            uint32_t lo = 0;
                            if (read_hex4(lo) && lo >= 0xDC00u && lo <= 0xDFFFu) {
                                cp = 0x10000u + (((cp - 0xD800u) << 10) | (lo - 0xDC00u));
                            }
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parse_value(Json& out, int depth) {
        if (depth > 48) return false;
        skip_ws();
        if (i >= s.size()) return false;
        char c = s[i];
        if (c == '"') {
            out.type = Json::Type::String;
            return parse_string(out.str);
        }
        if (c == '{') {
            ++i;
            out.type = Json::Type::Object;
            out.obj.clear();
            if (consume('}')) return true;
            while (true) {
                std::string k;
                if (!parse_string(k) || !consume(':')) return false;
                Json v;
                if (!parse_value(v, depth + 1)) return false;
                out.obj.emplace_back(std::move(k), std::move(v));
                if (consume('}')) return true;
                if (!consume(',')) return false;
            }
        }
        if (c == '[') {
            ++i;
            out.type = Json::Type::Array;
            out.arr.clear();
            if (consume(']')) return true;
            while (true) {
                Json v;
                if (!parse_value(v, depth + 1)) return false;
                out.arr.push_back(std::move(v));
                if (consume(']')) return true;
                if (!consume(',')) return false;
            }
        }
        if (s.substr(i, 4) == "true") { i += 4; out.type = Json::Type::Bool; out.b = true; return true; }
        if (s.substr(i, 5) == "false") { i += 5; out.type = Json::Type::Bool; out.b = false; return true; }
        if (s.substr(i, 4) == "null") { i += 4; out.type = Json::Type::Null; return true; }
        if (c == '-' || (c >= '0' && c <= '9')) {
            std::size_t start = i;
            if (s[i] == '-') ++i;
            while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
            if (i < s.size() && s[i] == '.') {
                ++i;
                while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
            }
            if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
                ++i;
                if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
                while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
            }
            std::string tmp(s.substr(start, i - start));
            char* endp = nullptr;
            out.num = std::strtod(tmp.c_str(), &endp);
            if (endp == tmp.c_str()) return false;
            out.type = Json::Type::Number;
            return true;
        }
        return false;
    }
};

} // namespace

bool parse_json(std::string_view input, Json& out) {
    Parser p{input, 0};
    if (!p.parse_value(out, 0)) return false;
    p.skip_ws();
    return p.i == p.s.size();
}

std::string json_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20u) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

} // namespace sai
