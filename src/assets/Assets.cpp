#include "Assets.h"

#include "archive/ArchiveReader.h"

namespace eld::asset {

Assets::Assets(const std::filesystem::path& cachePath)
    : cache_(cachePath),
      definitionSnapshot_(std::make_shared<const archive::Archive>(
          archive::ArchiveReader{}.read(cache_.open(cache::IndexId::Config), 2))),
      animations(cache_),
      animationFrames(animations),
      floors(cache_, definitionSnapshot_),
      fonts(cache_),
      identityKits(cache_, definitionSnapshot_),
      items(cache_, definitionSnapshot_),
      locations(cache_, definitionSnapshot_),
      regions(cache_),
      messageAnimations(cache_, definitionSnapshot_),
      messages(cache_, definitionSnapshot_),
      midi(cache_),
      textures(cache_),
      models(cache_),
      npcs(cache_, definitionSnapshot_),
      parameters(cache_, definitionSnapshot_),
      sequences(cache_, definitionSnapshot_),
      spotAnimations(cache_, definitionSnapshot_),
      sprites(cache_, eld::assets::image::SpriteArchive::Media),
      varbits(cache_, definitionSnapshot_),
      varps(cache_, definitionSnapshot_),
      widgets(cache_) {}

void Assets::refreshDefinitions() {
    std::lock_guard lock(definitionRefreshMutex_);
    const auto file = cache_.open(cache::IndexId::Config).get(2);
    auto snapshot = std::make_shared<const archive::Archive>(archive::ArchiveReader{}.read(file));
    floors.refresh(snapshot, file.entry());
    identityKits.refresh(snapshot, file.entry());
    items.refresh(snapshot, file.entry());
    locations.refresh(snapshot, file.entry());
    messages.refresh(snapshot, file.entry());
    messageAnimations.refresh(snapshot, file.entry());
    npcs.refresh(snapshot, file.entry());
    parameters.refresh(snapshot, file.entry());
    sequences.refresh(snapshot, file.entry());
    spotAnimations.refresh(snapshot, file.entry());
    varbits.refresh(snapshot, file.entry());
    varps.refresh(snapshot, file.entry());
    definitionSnapshot_ = std::move(snapshot);
}

}
