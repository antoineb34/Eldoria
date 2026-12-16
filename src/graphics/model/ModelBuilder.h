#pragma once

#include <memory>

#include "assets/model/Model.h"
#include "render/model/RenderModel.h"
#include "texture/TextureLibrary.h"

namespace eld::graphics {

class ModelDocument;

class ModelBuilder {
public:
    explicit ModelBuilder(
        TextureLibrary& textures);

    std::shared_ptr<const eld::render::RenderModel> build(
        const eld::assets::model::Model& source) const;
    std::shared_ptr<const eld::render::RenderModel> build(const ModelDocument& document) const;

private:
    TextureLibrary& textures_;
};

}
