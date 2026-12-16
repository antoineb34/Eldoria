#pragma once

#include "model/ModelReader.h"

namespace eld::graphics {

struct ModelWriteOptions {
    // Explicitly discard attributes the geometry-only export cannot carry.
    bool geometryOnly = false;
};

class ModelWriter {
public:
    std::vector<std::uint8_t> write(const ModelDocument& document, ModelFormat format,
                                    const ModelWriteOptions& options = {}) const;
    void write(const ModelDocument& document, const std::filesystem::path& path,
               ModelFormat format, const ModelWriteOptions& options = {}) const;
};

}
