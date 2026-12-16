#include "Assets.h"

#include "archive/ArchiveReader.h"

namespace eld::asset {

Assets::Assets(const std::filesystem::path& cachePath)
    : cache_(cachePath),
      definitionArchive_(std::make_shared<const eld::archive::Archive>(
          eld::archive::ArchiveReader{}.read(cache_.open(eld::cache::IndexId::Config), 2))),
      animations(cache_),
      animationFrames(animations),
      floors(cache_),
      fonts(cache_),
      identityKits(cache_),
      items(definitionArchive_),
      locations(definitionArchive_),
      regions(cache_),
      messageAnimations(cache_),
      messages(cache_),
      midi(cache_),
      textures(cache_),
      models(cache_),
      npcs(definitionArchive_),
      parameters(cache_),
      sequences(cache_, animationFrames),
      spotAnimations(cache_, models, sequences),
      sprites(cache_, eld::assets::image::SpriteArchive::Media),
      varbits(cache_),
      varps(cache_),
      widgets(cache_) {}

}
