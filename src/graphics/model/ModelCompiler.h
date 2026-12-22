#pragma once

#include <cstddef>
#include <unordered_map>

#include "assets/model/Model.h"
#include "model/ModelCompileError.h"
#include "model/document/ModelDocument.h"

namespace eld::graphics {

struct NativeTextureBinding {
    assets::image::TextureId id;
    bool opaque;
};

struct ModelCompileOptions {
    bool quantizeColor = false;
    bool quantizeAlpha = false;
    bool dropNonNativeAttributes = false;
    bool quantizePositions = false;
    bool normalizeTextureSampling = false;
    double maxUvError = 0.00001;
    std::unordered_map<model::Id, NativeTextureBinding> textures;
};

struct ModelConversionReport {
    std::size_t vertices = 0;
    std::size_t faces = 0;
    std::size_t textureMappings = 0;
    std::size_t normalizedSamplerFaces = 0;
    double maxPositionError = 0;
    double maxUvError = 0;
    // Diagnostics never alter the encoded model or authorize lossy conversion.
    std::size_t uClampedTriangles = 0;
    model::Id firstUClampedFace = 0;
    model::Id worstColorFace = 0;
    double maxColorErrorRgb8 = 0;
};

struct ModelCompilation {
    assets::model::Model model;
    ModelConversionReport report;
};

class ModelCompiler {
public:
    assets::model::Model compile(const ModelDocument& document,
                                 const ModelCompileOptions& options = {}) const;

    ModelCompilation compileWithReport(
        const ModelDocument& document,
        const ModelCompileOptions& options = {}) const;
};

}
