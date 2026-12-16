#pragma once

#include <cstdlib>
#include <filesystem>
#include <optional>

namespace eld::test {

inline std::optional<std::filesystem::path> nativeFixturePath(const char* variable) {
    if (const char* path = std::getenv(variable); path && *path) {
        return std::filesystem::canonical(path);
    }
    return std::nullopt;
}

}
