#pragma once

#include <memory>
#include <utility>

#include "assets/Assets.h"
#include "graphics/animation/AnimationLibrary.h"
#include "graphics/model/ModelLibrary.h"
#include "graphics/texture/TextureLibrary.h"

namespace eld::elforge {

// Stores hold references to their native cache. Keep the Forge snapshot alive
// until all stores and their dependent graphics libraries have been destroyed.
struct ProjectResources {
    explicit ProjectResources(std::shared_ptr<const cache::Cache> snapshot)
        : cache(std::move(snapshot)),
          assets(cache->list().at(0).path.parent_path()),
          animations(assets.sequences, assets.frames),
          textures(assets.textures),
          models(assets.models, textures) {}

    std::shared_ptr<const cache::Cache> cache;
    asset::Assets assets;
    graphics::AnimationLibrary animations;
    graphics::TextureLibrary textures;
    graphics::ModelLibrary models;
};

}
