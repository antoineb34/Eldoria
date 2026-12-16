#include "ModelLibrary.h"

namespace eld::graphics {

ModelLibrary::ModelLibrary(const eld::model::ModelStore& store, TextureLibrary& textures)
    : store_(store), builder_(textures) {}

std::shared_ptr<const eld::render::Model> ModelLibrary::get(eld::model::ModelId id) {
    const std::lock_guard lock(mutex_);
    if (const auto existing = models_.find(id); existing != models_.end()) {
        if (auto model = existing->second.lock()) {
            return model;
        }
    }

    auto model = builder_.build(store_.get(id));
    models_.insert_or_assign(id, model);
    return model;
}

std::shared_ptr<const eld::render::Model> ModelLibrary::create(const eld::model::NativeModel& source) {
    const std::lock_guard lock(mutex_);
    return builder_.build(source);
}

void ModelLibrary::invalidateMaterials() {
    const std::lock_guard lock(mutex_);
    models_.clear();
}

}
