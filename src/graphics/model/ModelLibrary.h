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
    std::shared_ptr<const eld::render::RenderModel> get(assets::model::ModelId id);
    void invalidate(assets::model::ModelId id);
    std::shared_ptr<const eld::render::RenderModel> reload(assets::model::ModelId id);

    void invalidateMaterials();
    // Publish transient model data without caching it under a native ID.
    std::shared_ptr<const eld::render::RenderModel> create(const eld::assets::model::Model& source);

private:
    struct CachedModel {
        std::weak_ptr<const assets::model::Model> source;
        std::weak_ptr<const render::RenderModel> renderModel;
    };

    const eld::assets::model::ModelStore& store_;
    ModelBuilder builder_;
    std::mutex mutex_;
    std::unordered_map<assets::model::ModelId, CachedModel> models_;
};

}
