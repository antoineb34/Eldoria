#include "ModelLibrary.h"

namespace eld::graphics {

ModelLibrary::ModelLibrary(const eld::assets::model::ModelStore& store, TextureLibrary& textures)
    : store_(store), builder_(textures) {}

std::shared_ptr<const eld::render::RenderModel> ModelLibrary::get(assets::model::ModelId id) {
    const std::lock_guard lock(mutex_);
    const auto source = store_.read(id);
    if (const auto existing = models_.find(id);
        existing != models_.end() && existing->second.source.lock() == source) {
        if (auto model = existing->second.renderModel.lock()) {
            return model;
        }
    }

    auto model = builder_.build(*source);
    models_.insert_or_assign(id, CachedModel{source, model});
    return model;
}

std::shared_ptr<const eld::render::RenderModel> ModelLibrary::create(const eld::assets::model::Model& source) {
    const std::lock_guard lock(mutex_);
    return builder_.build(source);
}

void ModelLibrary::invalidate(assets::model::ModelId id) {
    const std::lock_guard lock(mutex_);
    models_.erase(id);
}

std::shared_ptr<const eld::render::RenderModel> ModelLibrary::reload(assets::model::ModelId id) {
    store_.refresh(id);
    return get(id);
}

void ModelLibrary::invalidateMaterials() {
    const std::lock_guard lock(mutex_);
    models_.clear();
}

}
