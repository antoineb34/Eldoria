#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <vector>

#include "model/format/ModelReadError.h"

namespace eld::graphics::detail {

inline std::vector<std::uint8_t> readModelFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size < 0 || size > std::numeric_limits<int>::max()) {
        throw ModelReadError(ModelReadErrorKind::Io, "Could not open supported model size at " + path.string());
    }
    input.seekg(0);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!input.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
        throw ModelReadError(ModelReadErrorKind::Io, "Could not read model bytes at " + path.string());
    }
    return bytes;
}

}
