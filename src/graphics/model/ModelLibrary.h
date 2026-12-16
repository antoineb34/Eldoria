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
    std::shared_ptr<const eld::render::Model> get(std::uint16_t id);

    // Publish modified or transient model data without caching it under a native ID.
    void invalidateMaterials();

    std::shared_ptr<const eld::render::Model> create(const eld::model::ModelData& source);

private:
    std::shared_ptr<const eld::render::Model> buildModel(const eld::model::ModelData& source);

    const eld::model::ModelStore& store_;
    ModelBuilder builder_;
    std::mutex mutex_;
    std::unordered_map<std::uint16_t, std::weak_ptr<const eld::render::Model>> models_;
};

}
