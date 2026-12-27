#pragma once
#include <jansson.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace content_json
{
using Error = std::invalid_argument;

inline void Fields(json_t* obj, std::initializer_list<std::string_view> allowed)
{
    if (!json_is_object(obj)) throw Error("expected an object");
    const char* key;
    json_t* value;
    json_object_foreach(obj, key, value)
        if (std::find(allowed.begin(), allowed.end(), key) == allowed.end())
            throw Error("unknown field " + std::string(key));
}

inline std::string_view Text(json_t* obj, const char* key)
{
    const auto* value = json_object_get(obj, key);
    if (!json_is_string(value) || !json_string_length(value) || json_string_length(value) > 128)
        throw Error(std::string(key) + ": expected a non-empty string of at most 128 bytes");
    return {json_string_value(value), json_string_length(value)};
}

inline std::optional<float> Number(json_t* obj, const char* key, double low, double high)
{
    const auto* node = json_object_get(obj, key);
    if (!node) return {};
    const double value = json_number_value(node);
    if (!json_is_number(node) || !std::isfinite(value) || value < low || value > high)
        throw Error(std::string(key) + ": expected number in [" + std::to_string(low) +
                    ", " + std::to_string(high) + "]");
    return static_cast<float>(value);
}

using Json = std::unique_ptr<json_t, decltype(&json_decref)>;

inline Json Read(const std::filesystem::path& file)
{
    constexpr size_t limit = 64 * 1024;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(file, ec)))
        throw Error("expected a regular file");
    std::ifstream input(file, std::ios::binary);
    if (!input) throw Error("cannot open file");
    std::string data(limit+1, '\0');
    input.read(data.data(), data.size());
    if (input.bad() || !input.eof()) throw Error("read failure or exceeds 64 KiB");
    json_error_t error{};
    Json root(json_loadb(data.data(), input.gcount(), JSON_REJECT_DUPLICATES, &error), json_decref);
    if (!root) throw Error(std::to_string(error.line) + ":" + std::to_string(error.column) + ": " + error.text);
    return root;
}
}
