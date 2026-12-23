#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "session/Validation.h"

namespace eld::forge::recipe {
using Json = nlohmann::json;

[[noreturn]] inline void bad(const std::string& message) { throw ForgeError(ErrorKind::Recipe, message); }

inline void keys(const Json& value, std::initializer_list<std::string_view> allowed) {
    if (!value.is_object()) bad("Expected a JSON object");
    for (auto it = value.begin(); it != value.end(); ++it) {
        if (std::ranges::find(allowed, it.key()) == allowed.end()) bad("Unknown recipe property: " + it.key());
    }
}

template<class T>
T number(const Json& value) {
    if (value.is_number_unsigned()) {
        const auto n = value.get<std::uint64_t>();
        if (n <= static_cast<std::uint64_t>(std::numeric_limits<T>::max())) return static_cast<T>(n);
    } else if (value.is_number_integer()) {
        const auto n = value.get<std::int64_t>();
        if (n >= std::numeric_limits<T>::min() && n <= std::numeric_limits<T>::max()) return static_cast<T>(n);
    }
    bad("Recipe integer is outside its native range");
}

inline void array(const Json& value, std::size_t size) {
    if (!value.is_array() || value.size() != size) bad("Recipe array has the wrong length");
}

}
