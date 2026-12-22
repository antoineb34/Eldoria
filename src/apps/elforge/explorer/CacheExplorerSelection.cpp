#include "explorer/CacheExplorer.h"
#include "authoring/definition/DefinitionProperties.h"
#include "viewport/ViewerCamera.h"
#include "ui/InspectorCategories.h"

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
  if (explorerDisplayedKey_.empty() || playtestId(explorerDisplayedKey_)) return;
  if (!explorerTabs_.contains(explorerDisplayedKey_)) {
    explorerDocumentViews_.erase(explorerDisplayedKey_);
    return;
  }
  auto& saved = explorerDocumentViews_[explorerDisplayedKey_];
  saved.position = state_.camera.position;
  saved.rotation = state_.camera.rotation;
  saved.modelTransform = state_.modelTransform;
  saved.pivot = state_.viewportCameraPivot;
  saved.distance = state_.viewportCameraDistance;
  saved.orbit = state_.viewerAutoOrbit;
  saved.plane = state_.mapPlane;
  saved.mapYaw = state_.mapYaw;
  saved.mapPitch = state_.mapPitch;
  saved.mapDistance = state_.mapDistance;
  saved.tile = state_.selectedMapTile;
  saved.spawnDestination = state_.gameplaySpawnDestination;
  saved.selectedSpawn = state_.gameplaySpawnSelection;
  saved.spawnScope = gameplaySpawnScope_;
  saved.location = state_.selectedMapLocationOrdinal;
  if (state_.activeMap) {
    saved.mapOffset = state_.activeMap->cameraOffset;
    saved.placements = studio_.selection;
    saved.worldDraft = sharedDraft_;
    saved.worldRevision = sharedRevision_;
  }
  saved.search = explorerPropertySearch_;
  saved.sections = ui::InspectorCategories::explorerSections;
  saved.binary = explorerBinaryVisible_;
  saved.texture = viewportPanel_.textureOptions();
  saved.uv = uvViewPanel_;
  saved.animationOptions = animationOptions_;
  saved.timeline = sequenceTimeline_;
  const auto current = animationPlayer_.currentFrame();
  saved.nativeFrameId = current ? current->frame().id : -1;
  saved.sequence = animationSequenceId_;
  saved.previewUse = state_.animationView.selectedPreviewUseIndex;
  saved.selectedSequence = state_.animationView.selectedSequenceIndex;
  saved.animationDetails = state_.animationView.detailsVisible;
  saved.playback.reset();
  if (animationPlayer_.animation())
    saved.playback = DocumentPlayback::capture(animationPlayer_);
  if (explorerDisplayedKey_.starts_with(ModelDraftPrefix)) {
    saved.model = modelView_;
    saved.model.mesh = state_.studioSelectedMesh;
    saved.model.elements = state_.studioElements;
    saved.model.elementRevision = state_.studioElementRevision;
    saved.model.elementMode = state_.studioElementMode;
    saved.model.boxSelect = state_.studioBoxSelect;
    saved.model.elementKind = state_.studioElementKind;
    saved.model.gizmo = state_.viewportGizmoMode;
    if (modelAnimationPreview_)
      saved.model.resumeClip = DocumentPlayback::capture(modelAnimationPreview_->player);
  }
}

void CacheExplorer::restoreExplorerDocument() {
  explorerDisplayedKey_ = state_.selection.key;
  if (playtestId(explorerDisplayedKey_)) return;
  // A background Browse or Follow slot can be replaced while another tab
  // is active. Discard its presentation state along with its old identity.
  std::erase_if(explorerDocumentViews_, [&](const auto& entry) {
    return !explorerTabs_.contains(entry.first);
  });
  if (!initialExplorerSections_) initialExplorerSections_ = ui::InspectorCategories::explorerSections;
  const auto it = explorerDocumentViews_.find(explorerDisplayedKey_);
  const auto* view = it == explorerDocumentViews_.end() ? nullptr : &it->second;
  animationOptions_ = view ? view->animationOptions : AnimationPreviewOptions{};
  sequenceTimeline_ = view ? view->timeline : SequenceTimeline{};
  explorerPropertySearch_ = view ? view->search : std::array<char,128>{};
  ui::InspectorCategories::explorerSections = view ? view->sections : *initialExplorerSections_;
  explorerBinaryVisible_ = view && view->binary;
  viewportPanel_.setTextureOptions(view ? view->texture : TextureViewOptions{});
  uvViewPanel_ = view ? view->uv : UvViewPanel{};
  studio_.selection.clear();
  if (isModelDraft(state_.selection)) {
    modelView_ = view ? view->model : ModelDocumentView{};
    if (view) studio_.activate(modelView_.workspace);
    state_.studioSelectedMesh = modelView_.mesh;
    state_.studioElements = std::move(modelView_.elements);
    state_.studioElementRevision = modelView_.elementRevision;
    state_.studioElementKind = modelView_.elementKind;
    state_.studioElementMode = modelView_.elementMode;
    state_.studioBoxSelect = modelView_.boxSelect;
    state_.viewportGizmoMode = modelView_.gizmo;
  }
  if (!view) return;
  const auto& saved = *view;
  state_.animationView.selectedSequenceIndex = saved.selectedSequence;
  state_.animationView.detailsVisible = saved.animationDetails;
  if (!auxiliaryDocuments_.contains(explorerDisplayedKey_) &&
      !(authoringHost_ && state_.selection.type==CacheTreeNodeType::Animation)) {
    if (saved.previewUse < state_.animationView.previewUseIndices.size()) {
      state_.animationView.selectedPreviewUseIndex = saved.previewUse;
      activateAnimationPreviewUse(saved.previewUse);
    }
    if (saved.sequence && saved.sequence != animationSequenceId_) startAnimationView(saved.sequence);
    if (saved.playback && saved.sequence == animationSequenceId_ && animationPlayer_.animation()) {
      saved.playback->restore(animationPlayer_);
      rebuildAnimationFrame();
    }
  }
  state_.camera.position = saved.position;
  state_.camera.rotation = saved.rotation;
  // The linked model tab uses the identity transform. Restore the parent's
  // own orientation, including an NPC turned to face an action target.
  state_.modelTransform = saved.modelTransform;
  state_.viewportCameraPivot = saved.pivot;
  state_.viewportCameraDistance = saved.distance;
  state_.viewerAutoOrbit = saved.orbit;
  state_.mapPlane = saved.plane;
  state_.mapYaw = saved.mapYaw;
  state_.mapPitch = saved.mapPitch;
  state_.mapDistance = saved.mapDistance;
  if (state_.activeMap) {
    state_.activeMap->cameraOffset = saved.mapOffset;
    state_.selectedMapTile = saved.tile;
    if (state_.gameplaySpawnMode && saved.spawnScope == gameplayWorld_ + "/" + gameplayProfile_) {
      state_.gameplaySpawnDestination = saved.spawnDestination;
      state_.gameplaySpawnSelection = saved.selectedSpawn;
    }
    if (!editableRegionDocuments_.contains(explorerDisplayedKey_))
      state_.selectedMapLocationOrdinal = saved.location;
  }
  state_.mapViewportDirty = true;
}

void CacheExplorer::handleSelectionChanged() {
  rememberExplorerDocument();
  state_.sharedTransformDrag.reset();
  state_.studioGeometryAction=0;
  state_.viewerHighlightedFaces.clear();
  state_.npcHoveredSurface.reset();
  state_.npcInspectorHoveredSlot.reset();
  state_.npcComponentRequest.reset();
  npcReplacement_.reset();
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
  auxiliaryPreviewKey_.clear();

  state_.assetDumpStatus.clear();
  state_.assetPreviewError.clear();

  midiPlayer_.unload();

  state_.activeAnimation.reset();
  state_.animationView = {};
  state_.animationDumpStatus.clear();
  state_.animationExportStatus.clear();
  state_.animationExportAllRequested = false;

  state_.activeMidi.reset();
  state_.midiExportStatus.clear();
  state_.midiView = {};
  // A draft and a model both use the non-native presenter. Reopening
  // the same region still requires overlaying its working geometry.
  sharedRenderedRegion_.reset();
  state_.activeMap.reset();
  state_.gameplaySpawnGesture.reset();
  state_.gameplaySpawnDrop.reset();
  state_.gameplaySpawnDestination.reset();
  state_.gameplaySpawnSelection.reset();
  state_.mapViewError.clear();
  state_.selectedMapTile.reset();
  state_.selectedMapLocationOrdinal.reset();
  state_.activeModel.reset();
  state_.modelTransform = {};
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

  // A malformed member must leave the native bytes reachable and never
  // bring down the editor or retain the previous document's preview.
  try {
    loadSelectionPreview();
  } catch (const std::exception& error) {
    state_.assetPreviewError = error.what();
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

  restoreExplorerDocument();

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

void CacheExplorer::loadSelectionPreview() {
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
          projectAssets().frames, projectAssets().sequences, projectAnimations(), projectAssets().npcs, projectAssets().locations,
          projectAssets().spotAnimations, projectAssets().items, projectAssets().widgets,
          animationPresentationCatalog_);

      state_.activeAnimation = relations.inspect(
          static_cast<std::uint16_t>(state_.selection.fileId));

      rebuildAnimationPreviewUses();
    } catch (const std::exception &exception) {
      state_.activeAnimation.reset();
      state_.assetPreviewError = exception.what();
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
          projectAssets().midi.read(static_cast<std::uint16_t>(state_.selection.fileId));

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

      state_.assetPreviewError = message;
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
      const MapView view(projectAssets().regions, projectAssets().floors, projectAssets().locations,
                         projectAssets().models, projectModels(),
                         projectTextures());

      const auto id = static_cast<std::uint16_t>(state_.selection.regionId);
      const auto index = projectAssets().regions.index();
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
      state_.assetPreviewError = exception.what();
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
      const auto model = projectAssets().models.find(modelId);

      if (model) {
        const auto renderModel =
            projectModels().get(modelId);

        state_.activeModel = *model;

        state_.activeRenderModel = renderModel;
      }
    } catch (const std::exception &error) {
      state_.assetPreviewError = error.what();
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
      state_.activeTexture = projectTextures().find(textureId);
    } catch (const std::exception &error) {
      state_.assetPreviewError = error.what();
      state_.activeTexture.reset();
    }

    break;
  }

  case CacheTreeNodeType::Font: {
    if (state_.selection.archiveId != 1 || state_.selection.fileId < 0 ||
        state_.selection.fileId > std::numeric_limits<std::uint16_t>::max()) {
      break;
    }

    state_.activeFont = projectAssets().fonts.find(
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
      const auto definition = projectAssets().widgets.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (definition) {
        state_.activeInterface = *definition;

        state_.activeInterfaceDump =
            InterfaceInspector::inspect(*definition, projectAssets().widgets);

        if (definition->type == 6 && definition->modelId.has_value()) {
          try {
            const auto model = projectAssets().models.find(*definition->modelId);

            if (model) {
              state_.activeModel = *model;
              state_.activeRenderModel =
                  projectModels().get(*definition->modelId);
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
      const auto definition = projectAssets().messages.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (static_cast<bool>(definition)) {
        state_.activeMessage = *definition;
      }
    }

    break;
  }

  case CacheTreeNodeType::MessageAnimation: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = projectAssets().messageAnimations.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (static_cast<bool>(definition)) {
        state_.activeMessageAnimation = *definition;
      }
    }

    break;
  }

  case CacheTreeNodeType::Parameter: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = projectAssets().parameters.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (definition) {
        state_.activeParameter = *definition;
      }
    }

    break;
  }

  case CacheTreeNodeType::Varp: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = projectAssets().varps.find(
          static_cast<std::uint16_t>(state_.selection.definitionId));

      if (definition) {
        state_.activeVarp = *definition;
      }
    }

    break;
  }

  case CacheTreeNodeType::Varbit: {
    if (state_.selection.definitionId >= 0) {
      const auto definition = projectAssets().varbits.find(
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
    const auto definition = projectAssets().spotAnimations.find(id);

    if (definition) {
      state_.activeSpotAnimation = CacheExplorerState::SpotAnimationSelection{id, *definition};

      const SpotAnimationView view;

      std::optional<eld::assets::model::Model> model =
          view.build(*definition, projectAssets().models);

      if (model.has_value()) {
        state_.activeRenderModel = projectModels().create(*model);

        state_.activeModel = std::move(*model);

        std::optional<eld::assets::model::Model> animationSource =
            view.buildAnimationSource(*definition, projectAssets().models);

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
    if (const auto definition = projectAssets().sequences.find(id)) {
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

    const auto definition = projectAssets().items.find(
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

    const auto definition = projectAssets().npcs.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (definition) {
      state_.activeNpc = definition;

      const eld::graphics::NpcAppearanceBuilder view;

      std::optional<eld::assets::model::Model> model =
          view.build(*definition, projectAssets().models, false, npcOverrides(state_.selection.definitionId));

      if (model.has_value()) {
        state_.activeRenderModel = projectModels().create(*model);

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

    const auto definition = projectAssets().locations.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (definition) {
      state_.activeLocation = definition;


      std::optional<eld::assets::model::Model> model =
          eld::graphics::LocationAppearanceBuilder::buildPreview(*definition, projectAssets().models);

      if (model.has_value()) {
        state_.activeRenderModel = projectModels().create(*model);

        state_.activeModel = std::move(*model);

        std::optional<eld::assets::model::Model> animationSource =
            eld::graphics::LocationAppearanceBuilder::buildAnimationSource(*definition, projectAssets().models);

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

    const auto definition = projectAssets().identityKits.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (static_cast<bool>(definition)) {
      state_.activeIdentityKit = *definition;

      const eld::graphics::PlayerAppearanceBuilder view;

      std::optional<eld::assets::model::Model> model =
          view.buildKit(*definition, projectAssets().models);

      if (model.has_value()) {
        state_.activeRenderModel = projectModels().create(*model);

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

    const auto floor = projectAssets().floors.find(
        static_cast<std::uint16_t>(state_.selection.definitionId));

    if (static_cast<bool>(floor)) {
      state_.activeFloor = *floor;

      if (floor->textureId.has_value()) {
        state_.activeTexture = projectTextures().find(*floor->textureId);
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
      state_.activeImage = eld::graphics::JpegReader{}.read(*projectAssets().title.jpegBytes());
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
      const auto& store = state_.selection.archiveId == 1 ? projectAssets().titleSprites : projectAssets().sprites;
      if (const auto group = store.find(static_cast<std::uint16_t>(member), frameId)) {
        state_.activeSpritePreview = eld::graphics::SpriteBuilder{}.build(*group, frameId);
      }
    }

    break;
  }
  }
}

} // namespace eld::elforge
