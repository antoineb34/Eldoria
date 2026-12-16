#pragma once

#include <filesystem>

#include "ModelDocument.h"

namespace eld::graphics {

class ModelWriter {
public:
    std::string writeObj(const ModelDocument& document) const;
    void write(const std::filesystem::path& path, const ModelDocument& document) const;
};

}
