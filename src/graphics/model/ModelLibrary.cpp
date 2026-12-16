#include "ModelLibrary.h"

namespace eld::graphics {

ModelLibrary::ModelLibrary(const eld::model::ModelStore& store, TextureLibrary& textures)
    : store_(store), builder_(textures) {}

std::shared_ptr<const eld::render::Model> ModelLibrary::get(std::uint16_t id) {
    const std::lock_guard lock(mutex_);
    if (const auto existing = models_.find(id); existing != models_.end()) {
        if (auto model = existing->second.lock()) {
            return model;
        }
    }

    auto model = buildModel(store_.data(id));
    models_.insert_or_assign(id, model);
    return model;
}

std::shared_ptr<const eld::render::Model> ModelLibrary::create(const eld::model::ModelData& source) {
    const std::lock_guard lock(mutex_);
    return buildModel(source);
}

void ModelLibrary::invalidateMaterials() {
    const std::lock_guard lock(mutex_);
    models_.clear();
}

std::shared_ptr<const eld::render::Model> ModelLibrary::buildModel(const eld::model::ModelData& source) {
    return eld::render::Model::create(builder_.build(source));
}

}
