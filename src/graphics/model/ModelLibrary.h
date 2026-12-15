#pragma once

#include <cstdint>
#include <memory>
#include <unordered_map>

#include "ModelBuilder.h"
#include "model/ModelStore.h"

namespace eld::graphics {

class ModelLibrary {
public:
    ModelLibrary(const eld::model::ModelStore& store, TextureLibrary& textures);

    // Native models are shared by ID for the lifetime of this library.
    std::shared_ptr<const eld::render::Model> get(std::uint16_t id);

    // Publish modified or transient model data without caching it under a native ID.
    std::shared_ptr<const eld::render::Model> create(const eld::model::ModelData& source);

private:
    const eld::model::ModelStore& store_;
    ModelBuilder builder_;
    std::unordered_map<std::uint16_t, std::shared_ptr<const eld::render::Model>> models_;
};

}
