#pragma once

#include "ModelDocument.h"
#include "assets/model/Model.h"
#include "ModelCompileError.h"

namespace eld::assets::image { class TextureStore; }

namespace eld::graphics {

class ModelCompiler {
public:
    ModelCompiler() = default;
    explicit ModelCompiler(const eld::assets::image::TextureStore& textures);

    eld::assets::model::Model compile(const ModelDocument& document) const;

private:
    const eld::assets::image::TextureStore* textures_ = nullptr;
};

}
