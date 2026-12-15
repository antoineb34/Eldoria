#pragma once

#include <memory>

#include "model/NativeModel.h"
#include "render/model/Model.h"
#include "texture/TextureLibrary.h"

namespace eld::graphics {

class ModelBuilder {
public:
    explicit ModelBuilder(
        TextureLibrary& textures);

    std::shared_ptr<const eld::render::Model> build(
        const eld::model::NativeModel& source) const;

private:
    TextureLibrary& textures_;
};

}
