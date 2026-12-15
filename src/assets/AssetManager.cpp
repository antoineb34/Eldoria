#include "AssetManager.h"

namespace eld::asset {


AssetManager::AssetManager(const std::filesystem::path& cachePath)
    : cache_(cachePath),
      definitionArchive_(std::make_shared<const eld::archive::Archive>(
          eld::archive::load(cache_.open(eld::cache::IndexId::Config), 2))),
      animations(cache_),
      animationFrames(animations),
      floors(cache_),
      fonts(cache_),
      identityKits(cache_),
      items(definitionArchive_),
      locations(definitionArchive_),
      maps(cache_),
      messageAnimations(cache_),
      messages(cache_),
      midi(cache_),
      textures(cache_),
      models(cache_),
      npcs(definitionArchive_),
      parameters(cache_),
      sequences(cache_, animationFrames),
      spotAnimations(cache_, models, sequences),
      sprites(cache_, eld::sprite::SpriteArchive::Media),
      varbits(cache_),
      varps(cache_),
      widgets(cache_)

{
}

}