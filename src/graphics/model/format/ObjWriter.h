#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

#include "model/document/ModelDocument.h"

namespace eld::graphics {

struct ObjWriteOptions {
    // Explicitly discard attributes the geometry-only export cannot carry.
    bool geometryOnly = false;
};

class ObjWriter {
public:
    std::vector<std::uint8_t> write(const ModelDocument& document,
                                    const ObjWriteOptions& options = {}) const;
    void write(const ModelDocument& document, const std::filesystem::path& path,
               const ObjWriteOptions& options = {}) const;
};

}
