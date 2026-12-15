#pragma once

#include "model/ModelData.h"
#include "render/model/Model.h"
#include "texture/TextureLibrary.h"

namespace eld::graphics {

class ModelBuilder {
public:
    explicit ModelBuilder(
        TextureLibrary& textures);

    eld::render::Model build(
        const eld::model::ModelData& source);

private:
    TextureLibrary& textures_;
};

}
