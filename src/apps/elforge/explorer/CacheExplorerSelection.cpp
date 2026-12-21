#include "explorer/CacheExplorer.h"
#include "authoring/definition/DefinitionProperties.h"
#include "viewport/ViewerCamera.h"

#include <exception>
#include <limits>
#include <optional>
#include <string>
#include <utility>

#include "image/JpegReader.h"
#include "sprite/SpriteBuilder.h"
#include "inspection/InterfaceInspector.h"
#include "views/floor/FloorView.h"
#include "views/font/FontView.h"
#include "appearance/PlayerAppearanceBuilder.h"
#include "appearance/LocationAppearanceBuilder.h"
#include "views/map/MapView.h"
#include "appearance/NpcAppearanceBuilder.h"
#include "views/spot_animation/SpotAnimationView.h"

namespace eld::elforge {

void CacheExplorer::rememberExplorerDocument() {
  if (explorerDisplayedKey_.empty()) return;
  explorerDocumentViews_[explorerDisplayedKey_] = {
    state_.camera.position, state_.camera.rotation, state_.viewportCameraPivot,
    state_.viewportCameraDistance, state_.viewerAutoOrbit, state_.mapPlane,
    state_.mapYaw, state_.mapPitch, state_.mapDistance
  };
}

void CacheExplorer::restoreExplorerDocument() {
  explorerDisplayedKey_ = state_.selection.key;
  if (const auto it = explorerDocumentViews_.find(explorerDisplayedKey_);
      it != explorerDocumentViews_.end()) {
    const auto& saved = it->second;
    state_.camera.position = saved.position;
    state_.camera.rotation = saved.rotation;
    state_.viewportCameraPivot = saved.pivot;
    state_.viewportCameraDistance = saved.distance;
    state_.viewerAutoOrbit = saved.orbit;
    state_.mapPlane = saved.plane;
    state_.mapYaw = saved.mapYaw;
    state_.mapPitch = saved.mapPitch;
    state_.mapDistance = saved.mapDistance;
    state_.mapViewportDirty = true;
  }
}

void CacheExplorer::handleSelectionChanged() {
  if (inspectingNativeDocument_) rememberExplorerDocument();
  state_.sharedTransformDrag.reset();
  state_.studioGeometryAction=0;
  state_.viewerHighlightedFaces.clear();
  state_.studioDragPreview.reset();
  state_.npcScalePreview.reset();
  state_.npcPendingScale.reset();
  definitionTransientPreview_.reset();
  state_.viewerPickedColor.reset();
  state_.viewerColorPick=false;
  if (explorerOriginalKey_ != state_.selection.key) {
    explorerOriginalDefinition_.reset();
    explorerOriginalKey_.clear();
    studioDefinitionStatus_.clear();
  }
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
  state_.activePose.reset();
  modelAnimationPreview_.reset();
  state_.activeTexture.reset();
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
          assets_.frames, assets_.sequences, animationLibrary_, assets_.npcs, assets_.locations,
          assets_.spotAnimations, assets_.items, assets_.widgets,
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
          assets_.midi.read(static_cast<std::uint16_t>(state_.selection.fileId));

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
      const MapView view(assets_.regions, assets_.floors, assets_.locations,
                         assets_.models, modelLibrary_,
                         textureLibrary_);

      const auto id = static_cast<std::uint16_t>(state_.selection.regionId);
      const auto index = assets_.regions.index();
      const auto* entry = index.find(id);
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
      const auto model = assets_.models.find(modelId);

      if (model) {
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

    state_.activeFont = assets_.fonts.find(
        static_cast<std::uint16_t>(state_.selection.fileId));

    if (state_.activeFont) {
      const FontView view;

      state_.activeImage = view.build(*state_.activeFont);
    }

    break;
  }

  case CacheTreeNodeType::DefinitionGroup:
    break;

  case CacheTreeNodeType::Widget: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = assets_.widgets.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (definition) {
        state_.activeInterface = *definition;

        state_.activeInterfaceDump =
            InterfaceInspector::inspect(*definition, assets_.widgets);

        if (definition->type == 6 && definition->modelId.has_value()) {
          try {
            const auto model = assets_.models.find(*definition->modelId);

            if (model) {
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
      const auto definition = assets_.messages.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (static_cast<bool>(definition)) {
        state_.activeMessage = *definition;
      }
    }

    break;
  }

  case CacheTreeNodeType::MessageAnimation: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = assets_.messageAnimations.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (static_cast<bool>(definition)) {
        state_.activeMessageAnimation = *definition;
      }
    }

    break;
  }

  case CacheTreeNodeType::Parameter: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = assets_.parameters.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (definition) {
        state_.activeParameter = *definition;
      }
    }

    break;
  }

  case CacheTreeNodeType::Varp: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = assets_.varps.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (definition) {
        state_.activeVarp = *definition;
      }
    }

    break;
  }

  case CacheTreeNodeType::Varbit: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = assets_.varbits.find(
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

    const auto id = static_cast<std::uint16_t>(state_.selection.definitionId);
    const auto definition = assets_.spotAnimations.find(id);

    if (definition) {
      state_.activeSpotAnimation = CacheExplorerState::SpotAnimationSelection{id, *definition};

      const SpotAnimationView view;

      std::optional<eld::assets::model::Model> model =
          view.build(*definition, assets_.models);

      if (model.has_value()) {
        state_.activeRenderModel = modelLibrary_.create(*model);

        state_.activeModel = std::move(*model);

        std::optional<eld::assets::model::Model> animationSource =
            view.buildAnimationSource(*definition, assets_.models);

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

    const auto id = static_cast<std::uint16_t>(state_.selection.definitionId);
    if (const auto definition = assets_.sequences.find(id)) {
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

    const auto definition = assets_.items.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (static_cast<bool>(definition)) {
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

    const auto definition = assets_.npcs.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (definition) {
      state_.activeNpc = definition;

      const eld::graphics::NpcAppearanceBuilder view;

      std::optional<eld::assets::model::Model> model =
          view.build(*definition, assets_.models);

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

    const auto definition = assets_.locations.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (definition) {
      state_.activeLocation = definition;


      std::optional<eld::assets::model::Model> model =
          eld::graphics::LocationAppearanceBuilder::buildPreview(*definition, assets_.models);

      if (model.has_value()) {
        state_.activeRenderModel = modelLibrary_.create(*model);

        state_.activeModel = std::move(*model);

        std::optional<eld::assets::model::Model> animationSource =
            eld::graphics::LocationAppearanceBuilder::buildAnimationSource(*definition, assets_.models);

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

    const auto definition = assets_.identityKits.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (static_cast<bool>(definition)) {
      state_.activeIdentityKit = *definition;

      const eld::graphics::PlayerAppearanceBuilder view;

      std::optional<eld::assets::model::Model> model =
          view.buildKit(*definition, assets_.models);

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

    const auto floor = assets_.floors.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (static_cast<bool>(floor)) {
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
    if (state_.selection.archiveId == 1 && state_.selection.name == "title.dat") {
      state_.activeImage = eld::graphics::JpegReader{}.read(*assets_.title.jpegBytes());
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
    const int member = state_.selection.fileId;
    if (member >= 0 && member <= std::numeric_limits<std::uint16_t>::max()) {
      const auto& store = state_.selection.archiveId == 1 ? assets_.titleSprites : assets_.sprites;
      if (const auto group = store.find(static_cast<std::uint16_t>(member), frameId)) {
        state_.activeSpritePreview = eld::graphics::SpriteBuilder{}.build(*group, frameId);
      }
    }

    break;
  }
  }

  if (inspectingNativeDocument_ && editableDefinitionFamily(state_.selection.type) &&
      sharedDefinitions_.contains(state_.selection.key)) {
    try { previewStudioDefinition(); }
    catch (const std::exception& error) { studioDefinitionStatus_ = error.what(); }
  }

  // Frame newly opened assets without changing their geometry.
  // Animation playback does not trigger selection changes.
  if (inspectingNativeDocument_ && state_.activeRenderModel) {
    const bool autoOrbit = state_.viewerAutoOrbit;
    viewer::focusAsset(state_);
    state_.viewerAutoOrbit = autoOrbit;
  }

  if (inspectingNativeDocument_) restoreExplorerDocument();

  if (!inspectingNativeDocument_ &&
      studio_.workspace == eld::studio::Workspace::Assets) {

    const auto found =
        studioDefinitionDrafts_.find(state_.selection.key);

    if (found != studioDefinitionDrafts_.end() &&
        found->second) {

      try {
        previewStudioDefinition();
      } catch (const std::exception& error) {
        studioDefinitionStatus_ = error.what();
      }
    }
  }

}

} // namespace eld::elforge
