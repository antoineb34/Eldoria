#pragma once

#include <memory>

#include "assets/model/Model.h"
#include "ModelDocument.h"
#include "render/model/Model.h"
#include "texture/TextureLibrary.h"

namespace eld::graphics {

class ModelBuilder {
public:
    explicit ModelBuilder(
        TextureLibrary& textures);

    std::shared_ptr<const eld::render::Model> build(
        const eld::assets::model::Model& source) const;

    std::shared_ptr<const render::Model> build(const ModelDocument& document) const;

private:
    TextureLibrary& textures_;
};

}
