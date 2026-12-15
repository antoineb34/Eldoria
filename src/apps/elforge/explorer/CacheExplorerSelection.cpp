#include "explorer/CacheExplorer.h"

#include <exception>
#include <limits>
#include <optional>
#include <string>
#include <utility>

#include "inspection/InterfaceInspector.h"
#include "views/floor/FloorView.h"
#include "views/font/FontView.h"
#include "views/identity_kit/IdentityKitView.h"
#include "views/location/LocationView.h"
#include "views/map/MapView.h"
#include "views/npc/NpcView.h"
#include "views/spot_animation/SpotAnimationView.h"

namespace eld::elforge {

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
  state_.selectedMapLocIndex.reset();
  state_.activeModel.reset();
  state_.activeRenderModel.reset();
  state_.activeTexture.reset();
  state_.activeSprite.reset();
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
          animationLoader_, sequenceLoader_, npcLoader_, locationLoader_,
          spotAnimationLoader_, itemLoader_, widgetLoader_,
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
          midiLoader_.data(static_cast<std::uint16_t>(state_.selection.fileId));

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
      const MapView view(regions_, floorLoader_, locationLoader_,
                         modelStore_, modelLibrary_,
                         textureSystem_);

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
      if (const auto* texture = textureLoader_.find(textureId)) {
        state_.activeTexture = *texture;
      } else {
        state_.activeTexture.reset();
      }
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

    state_.activeFont = titleFontLoader_.find(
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
      const auto definition = widgetLoader_.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (definition) {
        state_.activeInterface = *definition;

        state_.activeInterfaceDump =
            InterfaceInspector::inspect(*definition, widgetLoader_);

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
      const auto definition = messageLoader_.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (definition.has_value()) {
        state_.activeMessage = *definition;
      }
    }

    break;
  }

  case CacheTreeNodeType::MessageAnimation: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = messageAnimationLoader_.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (definition.has_value()) {
        state_.activeMessageAnimation = *definition;
      }
    }

    break;
  }

  case CacheTreeNodeType::Parameter: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = parameterLoader_.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (definition) {
        state_.activeParameter = *definition;
      }
    }

    break;
  }

  case CacheTreeNodeType::Varp: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = varpLoader_.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (definition) {
        state_.activeVarp = *definition;
      }
    }

    break;
  }

  case CacheTreeNodeType::Varbit: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = varbitLoader_.find(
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

    const auto definition = spotAnimationLoader_.find(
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

    const auto definition = sequenceLoader_.find(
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

    const auto definition = itemLoader_.find(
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

    const auto definition = npcLoader_.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (definition) {
      state_.activeNpc = *definition;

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

    const auto definition = locationLoader_.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (definition.has_value()) {
      state_.activeLocation = *definition;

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

    const auto definition = identityKitLoader_.find(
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

    const auto floor = floorLoader_.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (floor.has_value()) {
      state_.activeFloor = *floor;

      if (floor->textureId.has_value()) {
        if (const auto* texture =
                textureLoader_.find(*floor->textureId)) {
          state_.activeTexture = *texture;
        } else {
          state_.activeTexture.reset();
        }
      }

      if (!state_.activeTexture.has_value() &&
          (floor->rgb.has_value() || floor->secondaryRgb.has_value())) {
        state_.activeImage = FloorView{}.build(*floor);
      }
    }

    break;
  }

  case CacheTreeNodeType::Image: {
    if (state_.selection.archiveId == 1 && !state_.selection.name.empty()) {
      state_.activeImage = titleLoader_.find(state_.selection.name);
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
          titleSpriteLoader_.find(state_.selection.name, frameId);
    } else if (state_.selection.archiveId == 4 &&
               state_.selection.fileId >= 0 &&
               state_.selection.fileId <=
                   std::numeric_limits<std::uint16_t>::max()) {
      state_.activeSprite = mediaSpriteLoader_.find(
          static_cast<std::uint16_t>(state_.selection.fileId), frameId);
    }

    break;
  }
  }
}

} // namespace eld::elforge
