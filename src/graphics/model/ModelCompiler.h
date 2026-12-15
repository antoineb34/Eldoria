#pragma once

#include "gltf/GltfDocument.h"
#include "model/NativeModel.h"
#include "ModelCompileError.h"

namespace eld::texture { class TextureStore; }

namespace eld::graphics {

class ModelCompiler {
public:
    ModelCompiler() = default;
    explicit ModelCompiler(const eld::texture::TextureStore& textures);

    eld::model::NativeModel compile(const GltfDocument& document) const;

private:
    const eld::texture::TextureStore* textures_ = nullptr;
};

}
