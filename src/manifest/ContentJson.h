#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>
#include <unordered_set>

#include <nlohmann/json.hpp>

#include "world/Position.h"

namespace eld::manifest {

using Json = nlohmann::json;

inline Json readJson(const std::filesystem::path& path) {
    std::ifstream input(path);
    if (!input) throw std::runtime_error("Could not open " + path.string());
    constexpr std::uintmax_t Limit = 4 * 1024 * 1024;
    if (std::filesystem::file_size(path) > Limit) throw std::runtime_error("Content file exceeds 4 MiB");
    std::vector<std::unordered_set<std::string>> keys;
    auto uniqueness = [&](int, Json::parse_event_t event, Json& entry) {
        if (event == Json::parse_event_t::object_start) keys.emplace_back();
        if (event == Json::parse_event_t::object_end) keys.pop_back();
        if (event == Json::parse_event_t::key && !keys.back().insert(entry.get<std::string>()).second) {
            throw std::invalid_argument("Duplicate field " + entry.get<std::string>());
        }
        return true;
    };
    try {
        return Json::parse(input, uniqueness);
    } catch (const std::exception& error) {
        throw std::invalid_argument(path.string() + ": " + error.what());
    }
}

template<class T>
T integer(const Json& value) {
    static_assert(std::is_integral_v<T>);
    if (!value.is_number_integer()) throw std::invalid_argument("Expected an integer");
    if (value.is_number_unsigned()) {
        if (value.get<std::uint64_t>() <= static_cast<std::uint64_t>(std::numeric_limits<T>::max())) {
            return static_cast<T>(value.get<std::uint64_t>());
        }
    } else {
        const auto n = value.get<std::int64_t>();
        if (std::in_range<T>(n)) return static_cast<T>(n);
    }
    throw std::invalid_argument("Integer out of range");
}

template<class T>
T number(const Json& obj, std::string_view key) {
    try {
        return integer<T>(obj.at(key));
    } catch (const std::exception& error) {
        throw std::invalid_argument(std::string(key) + ": " + error.what());
    }
}

template<class T>
T number(const Json& obj, std::string_view key, T fallback) {
    return obj.contains(key) ? number<T>(obj, key) : fallback;
}

inline world::TilePosition tile(const Json& value) {
    if (!value.is_array() || value.size() != 3) throw std::invalid_argument("Expected a tile [x, y, plane]");
    const world::TilePosition result{integer<int>(value[0]), integer<int>(value[1]), integer<int>(value[2])};
    if (result.x < 0 || result.x >= 16384 || result.y < 0 || result.y >= 16384 ||
        result.plane < 0 || result.plane >= 4) {
        throw std::invalid_argument("Tile coordinates or plane are out of range");
    }
    return result;
}

template<class T, class Convert>
std::vector<T> array(const Json& object, std::string_view key, Convert convert) {
    if (!object.contains(key)) return {};
    const auto& entries = object.at(key);
    if (!entries.is_array()) throw std::invalid_argument(std::string(key) + " must be an array");
    std::vector<T> values;
    values.reserve(entries.size());
    for (const auto& entry : entries) {
        try {
            values.push_back(convert(entry));
        } catch (const std::exception& error) {
            throw std::invalid_argument(std::string(key) + "[" + std::to_string(values.size()) + "]: " + error.what());
        }
    }
    return values;
}

inline void version(const Json& document) {
    if (number<unsigned>(document, "version") != 1) throw std::invalid_argument("Unsupported content schema version");
}

}
