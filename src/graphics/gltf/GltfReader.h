#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

#include "GltfDocument.h"
#include "GltfReadError.h"

namespace eld::graphics {

class GltfReader {
public:
    GltfDocument read(std::span<const std::uint8_t> bytes) const;
    GltfDocument read(const std::filesystem::path& path) const;

private:
    GltfDocument readBytes(std::vector<std::uint8_t> bytes) const;
};

}
