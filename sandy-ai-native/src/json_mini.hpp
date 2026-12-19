#pragma once
// Zero-dependency minimal RFC 8259 JSON value, parser & serializer for sandy-ai
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sai {

struct Json {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool b = false;
    double num = 0.0;
    std::string str;
    std::vector<Json> arr;
    std::vector<std::pair<std::string, Json>> obj;

    bool is_null() const { return type == Type::Null; }
    bool is_bool() const { return type == Type::Bool; }
    bool is_num() const { return type == Type::Number; }
    bool is_str() const { return type == Type::String; }
    bool is_arr() const { return type == Type::Array; }
    bool is_obj() const { return type == Type::Object; }

    const Json* get(std::string_view key) const {
        if (type != Type::Object) return nullptr;
        for (const auto& kv : obj) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }

    std::string str_or(std::string_view key, const std::string& def = "") const {
        const Json* v = get(key);
        return (v && v->is_str()) ? v->str : def;
    }

    double num_or(std::string_view key, double def = 0.0) const {
        const Json* v = get(key);
        return (v && v->is_num()) ? v->num : def;
    }

    int64_t int_or(std::string_view key, int64_t def = 0) const {
        const Json* v = get(key);
        return (v && v->is_num()) ? static_cast<int64_t>(v->num) : def;
    }

    bool bool_or(std::string_view key, bool def = false) const {
        const Json* v = get(key);
        return (v && v->is_bool()) ? v->b : def;
    }
};

bool parse_json(std::string_view input, Json& out);
std::string json_escape(std::string_view s);

} // namespace sai
