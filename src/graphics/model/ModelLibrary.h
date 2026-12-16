#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>

#include "ModelBuilder.h"
#include "model/ModelStore.h"

namespace eld::graphics {

class ModelLibrary {
public:
    ModelLibrary(const eld::assets::model::ModelStore& store, TextureLibrary& textures);

    // Share a native model by ID while an external owner keeps it alive.
    std::shared_ptr<const eld::render::Model> get(eld::assets::model::ModelId id);

    // Publish modified or transient model data without caching it under a native ID.
    std::shared_ptr<const eld::render::Model> create(const eld::assets::model::Model& source);
    void invalidate(eld::assets::model::ModelId id);
    std::shared_ptr<const eld::render::Model> reload(eld::assets::model::ModelId id);
    void invalidateMaterials();

private:
    const eld::assets::model::ModelStore& store_;
    ModelBuilder builder_;
    std::mutex mutex_;
    struct Entry {
        std::weak_ptr<const eld::assets::model::Model> source;
        std::weak_ptr<const eld::render::Model> render;
    };
    std::unordered_map<eld::assets::model::ModelId, Entry> models_;
};

}
