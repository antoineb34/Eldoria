#pragma once

#include <cstdint>
#include <filesystem>
#include <span>

#include "model/document/ModelDocument.h"
#include "model/format/ModelReadError.h"

namespace eld::graphics {

class ObjReader {
public:
    ModelDocument read(std::span<const std::uint8_t> bytes) const;
    ModelDocument read(const std::filesystem::path& path) const;
};

}
