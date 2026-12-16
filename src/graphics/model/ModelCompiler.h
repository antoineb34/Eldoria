#pragma once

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
    std::unordered_map<model::Id, NativeTextureBinding> textures;
};

class ModelCompiler {
public:
    assets::model::Model compile(const ModelDocument& document,
                                 const ModelCompileOptions& options = {}) const;
};

}
