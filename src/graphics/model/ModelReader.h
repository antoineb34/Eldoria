#pragma once

#include <filesystem>
#include <span>

#include "ModelDocument.h"

namespace eld::graphics {

enum class ModelFileFormat { Glb, Obj };

class ModelReader {
public:
    ModelDocument read(const std::filesystem::path& path) const;
    ModelDocument read(std::span<const std::uint8_t> bytes, ModelFileFormat format = ModelFileFormat::Glb) const;
};

}
