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
    ModelLibrary(const eld::model::ModelStore& store, TextureLibrary& textures);

    // Share a native model by ID while an external owner keeps it alive.
    std::shared_ptr<const eld::render::Model> get(eld::model::ModelId id);

    // Publish modified or transient model data without caching it under a native ID.
    std::shared_ptr<const eld::render::Model> create(const eld::model::NativeModel& source);
    void invalidateMaterials();

private:
    const eld::model::ModelStore& store_;
    ModelBuilder builder_;
    std::mutex mutex_;
    std::unordered_map<eld::model::ModelId, std::weak_ptr<const eld::render::Model>> models_;
};

}
