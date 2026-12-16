#include "Assets.h"

namespace eld::asset {

Assets::Assets(const std::filesystem::path& cachePath)
    : cache_(cachePath),
      definitionArchive_(std::make_shared<eld::definition::DefinitionArchive>(cache_)),
      animations(cache_),
      animationFrames(animations),
      floors(definitionArchive_),
      fonts(cache_),
      identityKits(definitionArchive_),
      items(definitionArchive_),
      locations(definitionArchive_),
      regions(cache_),
      messageAnimations(definitionArchive_),
      messages(definitionArchive_),
      midi(cache_),
      textures(cache_),
      models(cache_),
      npcs(definitionArchive_),
      parameters(definitionArchive_),
      sequences(definitionArchive_),
      spotAnimations(definitionArchive_),
      sprites(cache_, eld::assets::image::SpriteArchive::Media),
      varbits(definitionArchive_),
      varps(definitionArchive_),
      widgets(cache_) {}

}
