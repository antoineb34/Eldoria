#include "ModelLibrary.h"

namespace eld::graphics {

ModelLibrary::ModelLibrary(const eld::model::ModelStore& store, TextureLibrary& textures)
    : store_(store), builder_(textures) {}

std::shared_ptr<const eld::render::Model> ModelLibrary::get(std::uint16_t id) {
    if (const auto existing = models_.find(id); existing != models_.end()) {
        return existing->second;
    }

    const auto inserted = models_.emplace(id, create(store_.get(id)));
    return inserted.first->second;
}

std::shared_ptr<const eld::render::Model> ModelLibrary::create(const eld::model::ModelData& source) {
    return eld::render::Model::create(builder_.build(source));
}

}
