#include "explorer/CacheExplorer.h"

#include <cstring>
#include <exception>
#include <limits>
#include <optional>
#include <string>
#include <utility>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include <stb/stb_image.h>

#include "inspection/InterfaceInspector.h"
#include "views/floor/FloorView.h"
#include "views/font/FontView.h"
#include "views/identity_kit/IdentityKitView.h"
#include "views/location/LocationView.h"
#include "views/map/MapView.h"
#include "views/npc/NpcView.h"
#include "views/spot_animation/SpotAnimationView.h"

namespace eld::elforge {
namespace {

eld::image::RgbaImage readTitleImage(std::span<const std::uint8_t> bytes) {
  if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
    throw std::runtime_error("Title JPEG is too large");
  }
  int width = 0;
  int height = 0;
  int channels = 0;
  const auto pixels = std::unique_ptr<stbi_uc, decltype(&stbi_image_free)>(
      stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()),
                            &width, &height, &channels, STBI_rgb_alpha), stbi_image_free);
  if (!pixels) {
    throw std::runtime_error("Invalid title JPEG");
  }
  eld::image::RgbaImage image{static_cast<std::uint32_t>(width),
                             static_cast<std::uint32_t>(height), {}};
  image.pixels.resize(static_cast<std::size_t>(width) * height);
  std::memcpy(image.pixels.data(), pixels.get(), image.bytes().size());
  return image;
}

}


void CacheExplorer::handleSelectionChanged() {
  resetAnimationView();

  state_.assetDumpStatus.clear();

  midiPlayer_.unload();

  state_.activeAnimation.reset();
  state_.animationView = {};
  state_.animationDumpStatus.clear();
  state_.animationExportStatus.clear();
  state_.animationExportAllRequested = false;

  state_.activeMidi.reset();
  state_.midiExportStatus.clear();
  state_.midiView = {};
  state_.activeMap.reset();
  state_.mapViewError.clear();
  state_.selectedMapTile.reset();
  state_.selectedMapLocationOrdinal.reset();
  state_.activeModel.reset();
  state_.activeRenderModel.reset();
  state_.activeTexture.reset();
  state_.activeSprite.reset();
  state_.activeSpritePreview.reset();
  state_.activeImage.reset();
  state_.activeFont.reset();
  state_.activeFloor.reset();
  state_.activeIdentityKit.reset();
  state_.activeLocation.reset();
  state_.activeNpc.reset();
  state_.activeItem.reset();
  state_.activeSequence.reset();
  state_.activeSpotAnimation.reset();
  state_.activeVarp.reset();
  state_.activeVarbit.reset();
  state_.activeParameter.reset();
  state_.activeMessage.reset();
  state_.activeMessageAnimation.reset();
  state_.activeInterface.reset();
  state_.activeInterfaceDump.clear();

  switch (state_.selection.type) {
  case CacheTreeNodeType::Root:
  case CacheTreeNodeType::Index:
  case CacheTreeNodeType::Archive:
  case CacheTreeNodeType::File:
  case CacheTreeNodeType::ArchiveFile:
    break;

  case CacheTreeNodeType::Animation: {
    if (state_.selection.fileId < 0 ||
        state_.selection.fileId > std::numeric_limits<std::uint16_t>::max()) {
      break;
    }

    try {
      const AnimationInspector relations(
          animationStore_, sequenceStore_, npcStore_, locationStore_,
          spotAnimationStore_, itemStore_, widgetStore_,
          animationPresentationCatalog_);

      state_.activeAnimation = relations.inspect(
          static_cast<std::uint16_t>(state_.selection.fileId));

      rebuildAnimationPreviewUses();
    } catch (const std::exception &exception) {
      state_.activeAnimation.reset();
      state_.animationExportStatus =
          std::string("Failed to inspect animation: ") + exception.what();
    }

    break;
  }

  case CacheTreeNodeType::Midi: {
    if (state_.selection.fileId < 0 ||
        state_.selection.fileId > std::numeric_limits<std::uint16_t>::max()) {
      break;
    }

    try {
      state_.activeMidi =
          midiStore_.data(static_cast<std::uint16_t>(state_.selection.fileId));

      if (midiPlayer_.isAvailable()) {
        if (midiPlayer_.load(state_.activeMidi->bytes)) {
          state_.midiView.playbackStatus = "Ready to play";
        } else {
          state_.midiView.playbackStatus = midiPlayer_.statusMessage();
        }
      } else {
        state_.midiView.playbackStatus = midiPlayer_.statusMessage();
      }
    } catch (const std::exception &exception) {
      const std::string message =
          std::string("Failed to load MIDI: ") + exception.what();

      state_.midiExportStatus = message;
      state_.midiView.playbackStatus = message;
    }

    break;
  }

  case CacheTreeNodeType::MapRegion: {
    if (state_.selection.regionId < 0 ||
        state_.selection.regionId > std::numeric_limits<std::uint16_t>::max()) {
      state_.mapViewError = "Selected map region id is invalid";
      break;
    }

    try {
      const MapView view(regions_, floorStore_, locationStore_,
                         modelStore_, modelLibrary_,
                         textureLibrary_);

      const auto id = static_cast<std::uint16_t>(state_.selection.regionId);
      const auto* entry = mapIndex_.find(id);
      if (!entry) {
        throw std::out_of_range("map_index has no region " + std::to_string(id));
      }
      state_.activeMap = view.build(*entry);

      resetMapView(state_.mapPlane, state_.mapYaw, state_.mapPitch,
                   state_.mapDistance);

      state_.mapShowTerrain = true;
      state_.mapShowLocs = true;
      state_.mapViewportDirty = true;
    } catch (const std::exception &exception) {
      state_.activeMap.reset();
      state_.mapViewError = exception.what();
    }

    break;
  }

  case CacheTreeNodeType::Model: {
    if (state_.selection.fileId < 0 ||
        state_.selection.fileId > std::numeric_limits<std::uint16_t>::max()) {
      break;
    }

    const std::uint16_t modelId =
        static_cast<std::uint16_t>(state_.selection.fileId);

    try {
      const eld::model::ModelData* model = modelStore_.find(modelId);

      if (model != nullptr) {
        const auto renderModel =
            modelLibrary_.get(modelId);

        state_.activeModel = *model;

        state_.activeRenderModel = renderModel;
      }
    } catch (const std::exception &) {
      state_.activeModel.reset();
      state_.activeRenderModel.reset();
    }

    break;
  }

  case CacheTreeNodeType::Texture: {
    if (state_.selection.fileId < 0 ||
        state_.selection.fileId > std::numeric_limits<std::uint16_t>::max()) {
      break;
    }

    const std::uint16_t textureId =
        static_cast<std::uint16_t>(state_.selection.fileId);

    try {
      state_.activeTexture = textureLibrary_.find(textureId);
    } catch (const std::exception &) {
      state_.activeTexture.reset();
    }

    break;
  }

  case CacheTreeNodeType::Font: {
    if (state_.selection.archiveId != 1 || state_.selection.fileId < 0 ||
        state_.selection.fileId > std::numeric_limits<std::uint16_t>::max()) {
      break;
    }

    state_.activeFont = titleFontStore_.find(
        static_cast<std::uint16_t>(state_.selection.fileId));

    if (state_.activeFont.has_value()) {
      const FontView view;

      state_.activeImage = view.build(*state_.activeFont);
    }

    break;
  }

  case CacheTreeNodeType::DefinitionGroup:
    break;

  case CacheTreeNodeType::Widget: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = widgetStore_.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (definition) {
        state_.activeInterface = *definition;

        state_.activeInterfaceDump =
            InterfaceInspector::inspect(*definition, widgetStore_);

        if (definition->type == 6 && definition->modelId.has_value()) {
          try {
            const eld::model::ModelData* model = modelStore_.find(*definition->modelId);

            if (model != nullptr) {
              state_.activeModel = *model;
              state_.activeRenderModel =
                  modelLibrary_.get(*definition->modelId);
            }
          } catch (const std::exception &) {
            state_.activeModel.reset();
            state_.activeRenderModel.reset();
          }
        }

        if (!state_.activeRenderModel) {
          state_.activeImage.reset();
        }
      }
    }

    break;
  }

  case CacheTreeNodeType::Message: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = messageStore_.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (definition.has_value()) {
        state_.activeMessage = *definition;
      }
    }

    break;
  }

  case CacheTreeNodeType::MessageAnimation: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = messageAnimationStore_.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (definition.has_value()) {
        state_.activeMessageAnimation = *definition;
      }
    }

    break;
  }

  case CacheTreeNodeType::Parameter: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = parameterStore_.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (definition) {
        state_.activeParameter = *definition;
      }
    }

    break;
  }

  case CacheTreeNodeType::Varp: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = varpStore_.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (definition) {
        state_.activeVarp = *definition;
      }
    }

    break;
  }

  case CacheTreeNodeType::Varbit: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = varbitStore_.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (definition) {
        state_.activeVarbit = *definition;
      }
    }

    break;
  }

  case CacheTreeNodeType::SpotAnimation: {
    if (state_.selection.definitionId < 0 ||
        state_.selection.definitionId >
            std::numeric_limits<std::uint16_t>::max()) {
      break;
    }

    const auto definition = spotAnimationStore_.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (definition) {
      state_.activeSpotAnimation = *definition;

      const SpotAnimationView view;

      std::optional<eld::model::ModelData> model =
          view.build(*definition, modelStore_);

      if (model.has_value()) {
        state_.activeRenderModel = modelLibrary_.create(*model);

        state_.activeModel = std::move(*model);

        std::optional<eld::model::ModelData> animationSource =
            view.buildAnimationSource(*definition, modelStore_);

        if (animationSource.has_value()) {
          animationSource_ = *animationSource;
          animationTargetKind_ = AnimationTargetKind::SpotAnimation;

          startAnimationView(definition->sequenceId);
        }
      }
    }

    break;
  }

  case CacheTreeNodeType::Sequence: {
    if (state_.selection.definitionId < 0 ||
        state_.selection.definitionId >
            std::numeric_limits<std::uint16_t>::max()) {
      break;
    }

    const auto definition = sequenceStore_.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (definition) {
      state_.activeSequence = *definition;
    }

    break;
  }

  case CacheTreeNodeType::Item: {
    if (state_.selection.definitionId < 0 ||
        state_.selection.definitionId >
            std::numeric_limits<std::uint16_t>::max()) {
      break;
    }

    const auto definition = itemStore_.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (definition.has_value()) {
      state_.activeItem = *definition;
      showItemInventoryView();
    }

    break;
  }

  case CacheTreeNodeType::Npc: {
    if (state_.selection.definitionId < 0 ||
        state_.selection.definitionId >
            std::numeric_limits<std::uint16_t>::max()) {
      break;
    }

    const auto definition = npcStore_.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (definition) {
      state_.activeNpc = definition;

      const NpcView view;

      std::optional<eld::model::ModelData> model =
          view.build(*definition, modelStore_);

      if (model.has_value()) {
        state_.activeRenderModel = modelLibrary_.create(*model);

        state_.activeModel = std::move(*model);

        animationSource_ = *state_.activeModel;

        animationTargetKind_ = AnimationTargetKind::Npc;

        const std::optional<std::uint16_t> initialSequence =
            definition->idleAnimationId.has_value()
                ? definition->idleAnimationId
                : definition->walkAnimationId;

        startAnimationView(initialSequence);
      }
    }

    break;
  }

  case CacheTreeNodeType::Location: {
    if (state_.selection.definitionId < 0 ||
        state_.selection.definitionId >
            std::numeric_limits<std::uint16_t>::max()) {
      break;
    }

    const auto definition = locationStore_.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (definition) {
      state_.activeLocation = definition;

      const LocationView view;

      std::optional<eld::model::ModelData> model =
          view.build(*definition, modelStore_);

      if (model.has_value()) {
        state_.activeRenderModel = modelLibrary_.create(*model);

        state_.activeModel = std::move(*model);

        std::optional<eld::model::ModelData> animationSource =
            view.buildAnimationSource(*definition, modelStore_);

        if (animationSource.has_value()) {
          animationSource_ = *animationSource;
          animationTargetKind_ = AnimationTargetKind::Location;

          startAnimationView(definition->animationId);
        }
      }
    }

    break;
  }

  case CacheTreeNodeType::IdentityKit: {
    if (state_.selection.definitionId < 0 ||
        state_.selection.definitionId >
            std::numeric_limits<std::uint16_t>::max()) {
      break;
    }

    const auto definition = identityKitStore_.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (definition.has_value()) {
      state_.activeIdentityKit = *definition;

      const IdentityKitView view;

      std::optional<eld::model::ModelData> model =
          view.build(*definition, modelStore_);

      if (model.has_value()) {
        state_.activeRenderModel = modelLibrary_.create(*model);

        state_.activeModel = std::move(*model);
      }
    }

    break;
  }

  case CacheTreeNodeType::Floor: {
    if (state_.selection.definitionId < 0 ||
        state_.selection.definitionId >
            std::numeric_limits<std::uint16_t>::max()) {
      break;
    }

    const auto floor = floorStore_.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (floor.has_value()) {
      state_.activeFloor = *floor;

      if (floor->textureId.has_value()) {
        state_.activeTexture = textureLibrary_.find(*floor->textureId);
      }

      if (!state_.activeTexture &&
          (floor->rgb.has_value() || floor->secondaryRgb.has_value())) {
        state_.activeImage = FloorView{}.build(*floor);
      }
    }

    break;
  }

  case CacheTreeNodeType::Image: {
    if (state_.selection.archiveId == 1 && !state_.selection.name.empty()) {
      if (const auto* file = titleStore_.find(state_.selection.name)) {
        state_.activeImage = readTitleImage(file->payload);
      }
    }

    break;
  }

  case CacheTreeNodeType::Sprite:
  case CacheTreeNodeType::SpriteFrame: {
    const int selectedFrame =
        state_.selection.frameId >= 0 ? state_.selection.frameId : 0;

    if (selectedFrame > std::numeric_limits<std::uint16_t>::max()) {
      break;
    }

    const auto frameId = static_cast<std::uint16_t>(selectedFrame);

    if (state_.selection.archiveId == 1 && !state_.selection.name.empty()) {
      state_.activeSprite =
          titleSpriteStore_.find(state_.selection.name, frameId);
    } else if (state_.selection.archiveId == 4 &&
               state_.selection.fileId >= 0 &&
               state_.selection.fileId <=
                   std::numeric_limits<std::uint16_t>::max()) {
      state_.activeSprite = mediaSpriteStore_.find(
          static_cast<std::uint16_t>(state_.selection.fileId), frameId);
    }
    if (state_.activeSprite) {
      state_.activeSpritePreview =
          eld::graphics::TextureBuilder{}.build(*state_.activeSprite->image, frameId);
    }

    break;
  }
  }
}

} // namespace eld::elforge
