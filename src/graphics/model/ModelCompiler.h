#pragma once

#include "gltf/GltfDocument.h"
#include "model/NativeModel.h"
#include "ModelCompileError.h"

namespace eld::assets::image { class TextureStore; }

namespace eld::graphics {

class ModelCompiler {
public:
    ModelCompiler() = default;
    explicit ModelCompiler(const eld::assets::image::TextureStore& textures);

    eld::model::NativeModel compile(const GltfDocument& document) const;

private:
    const eld::assets::image::TextureStore* textures_ = nullptr;
};

}
