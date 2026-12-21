#pragma once

#include "views/model/UvViewPanel.h"
#include "explorer/raw/HexInspector.h"
#include "authoring/definition/DefinitionTransaction.h"
#include "explorer/ExplorerPreferences.h"
#include "inspection/RelationshipsPanel.h"


#include "explorer/catalog/AssetBrowser.h"

#include "inspection/WorldInspection.h"
#include "live/LiveService.h"
#include "world/PlaytestSnapshot.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include <string>

#include <SDL3/SDL.h>

#include "assets/Assets.h"
#include "midi/MidiPlayer.h"

#include "graphics/animation/AnimationLibrary.h"
#include "graphics/animation/AnimationPlayer.h"
#include "apps/content/animation/AnimationPresentationCatalog.h"
#include "graphics/animation/ModelAnimator.h"
#include "assets/model/Model.h"

#include "explorer/CacheExplorerState.h"
#include "editor/EditorSession.h"
#include "workspaces/world/SceneHierarchy.h"
#include "explorer/tree/CacheTreeBuilder.h"
#include "appearance/ItemAppearanceBuilder.h"

#include "explorer/tree/CacheTreePanel.h"
#include "inspection/AssetDetailsPanel.h"
#include "viewport/ViewportPanel.h"

#include "animation/AnimationLibrary.h"

#include "model/ModelLibrary.h"
#include "texture/TextureLibrary.h"
#include "animation/FrameSession.h"
#include "image/ImageSession.h"
#include "definition/DefinitionSession.h"
#include "model/ModelSession.h"


namespace eld::elforge {

class CacheExplorer {
public:
  CacheExplorer(const std::filesystem::path& cache, const std::filesystem::path& animationBindings, std::filesystem::path output);

  bool initialize();
  void shutdown();

  void handleEvent(const SDL_Event &event);

  void update();
  void renderUi();
  void renderCacheExplorerUi();
  HexInspector hexInspector_;
  RelationshipsPanel relationshipsPanel_;

  struct AnimationThumbnail {
    SDL_Texture* texture = nullptr;
    std::size_t frame = 0;
  };

  std::string animationThumbnailSource_;
  std::map<std::uint16_t,AnimationThumbnail>
      animationThumbnails_;

  SDL_Texture* animationThumbnail(
      std::uint16_t sequenceId,bool hovered);

  void clearAnimationThumbnails();

  bool explorerRelationshipsOpen_ = true;
  float explorerRelationshipsWidth_ = 126.f;
  std::vector<CacheSelection> explorerHistory_;
  std::size_t explorerHistoryIndex_ = 0;
  UvViewPanel uvViewPanel_;
  struct ExplorerTab {
    CacheSelection selection;
  };

  std::vector<ExplorerTab> explorerTabs_;
  struct DocumentSaveState {
      bool managed=false, dirty=false, collaboratorEdited=false, owned=false;
  };
  std::map<std::string,DocumentSaveState> documentSaveStates_;
  std::optional<std::string> documentDraftName(const CacheSelection& selection) const;
  const char* documentDraftStatus(const std::string& name) const;
  void refreshDocumentSaveStates();
  void saveCurrentDocument();
  bool discardClosingDocument(const CacheSelection& selection);
  bool explorerBinaryVisible_ = false;
  bool explorerNavigationOpen_ = true;
  bool explorerInspectorOpen_ = true;
  std::array<char,128> explorerPropertySearch_{};
  struct ExplorerDocumentView {
    eld::math::Vec3 position, rotation, pivot;
    float distance;
    bool orbit;
    std::size_t plane;
    float mapYaw, mapPitch, mapDistance;
  };
  std::map<std::string, ExplorerDocumentView> explorerDocumentViews_;
  std::string explorerDisplayedKey_;
  void rememberExplorerDocument();
  void restoreExplorerDocument();
  bool explorerInspectorExpanded_ = false;
  float explorerNavigationWidth_ = 240.f;
  float explorerInspectorWidth_ = 420.f;


  void setDocumentInspection(bool enabled) {
    if (inspectingNativeDocument_ == enabled)
      return;

    if (inspectingNativeDocument_) {
      rememberExplorerDocument();
      explorerDisplayedKey_.clear();
    }
    cancelStudioTool();
    inspectingNativeDocument_ = enabled;
    state_.studioPendingMove.reset();
    state_.studioDragPreview.reset();
    state_.sharedTransformDrag.reset();
    state_.studioMoveAllowed = false;
    state_.studioGeometryAction = 0;
    state_.studioGeometryTools = false;
    state_.npcScaleCanStart = false;
    state_.npcScaleTarget.reset();
    state_.npcScalePreview.reset();
    state_.npcPendingScale.reset();
    state_.npcScaleTool = false;
    definitionTransientPreview_.reset();
    state_.viewerColorPick = false;
    state_.viewerPickedColor.reset();
    state_.explorerGeometryRequest.reset();
    state_.readOnlyViewer = enabled;
    sharedRenderedRegion_.reset();
    state_.worldEditor.draftOpen = false;
    state_.studioWorldCanvas = false;
    state_.compactWorldCanvas = false;
    state_.worldEditor.enabled = false;
    state_.mapViewportDirty = true;
  }

  bool consumePlayRequest() {
    return std::exchange(studioPlayRequested_, false);
  }

  void cancelStudioTool() {
    studio_.cancel();
    state_.paintStroke.reset();
    state_.worldClick.reset();
    state_.objectDrag.reset();
    state_.worldEditor.tool = WorldEditorTool::Select;
    state_.worldEditor.gesture.cancel();
    state_.worldEditor.pendingStroke.reset();
    state_.selectedMapLocationOrdinal.reset();
    state_.selectedMapTile.reset();
  }

  std::optional<eld::world::TilePosition> selectedWorldTile() const;
  bool hasWorldDraft() const {
    return authoringHost_ ? sharedDraftOpen_ : bool(worldSession_);
  }

  void attachAuthoringHost(eld::forge::LiveServiceHost* host) {
    authoringHost_ = host;
  }

  std::unique_ptr<eld::forge::PlaytestSnapshot>
      createPlaytestSnapshot(
          const std::filesystem::path& source);

  void prepareViewport(SDL_Renderer *renderer);

  void renderViewport(SDL_Renderer *renderer);

private:
  void handleSelectionChanged();
  void reloadCacheViews();
  void renderImageForge();
  void renderDefinitionForge();
  void renderStudioAssetInspector();
  void renderExplorerDefinitionEditor();
  void prepareExplorerDefinition();
  bool renderAssetCommit(eld::forge::live::Workspace& workspace,const std::string& name,
                         std::uint64_t revision,bool enabled,std::string& status);
  std::optional<std::string> newDefinitionModelPrompt_;
  struct DefinitionModelPickerState {
    std::string identity, field;
    std::size_t index=0;
    std::array<char,96> search{},npcSearch{};
    std::optional<std::uint16_t> sourceNpc;
  } explorerModelPicker_;
  const eld::forge::DefinitionSession* explorerDefinitionSnapshot() const;
  void submitExplorerDefinition(const eld::forge::DefinitionDraft& value, std::uint64_t expectedRevision);
  std::unique_ptr<eld::forge::DefinitionSession> explorerOriginalDefinition_;
  std::string explorerOriginalKey_;
  struct ExplorerFieldBuffer {
    std::string identity;
    std::vector<char> text;
    std::string error;
  } explorerFieldBuffer_;
  struct ExplorerRecolorBuffer {
    std::size_t index = 0;
    int source = 0, destination = 0;
    std::array<float,3> rgb{};
    std::string error;
  } explorerRecolorBuffer_;
  void updateExplorerNpcGizmo();
  std::shared_ptr<const eld::render::RenderModel> definitionTransientPreview_;
  void previewStudioDefinition();

  struct SharedDefinitionView {
      std::string name;
      std::uint64_t revision = 0;
      std::uint64_t previewRevision = 0;
      bool fresh = false;
      bool delivered = false;
      bool canUndo = false;
      bool canRedo = false;
  };

  std::optional<DefinitionTransaction> pendingDefinitionTransaction_;
  void flushDefinitionTransaction(bool blocking = false);
  std::map<std::string, SharedDefinitionView>
      sharedDefinitions_;

  bool syncStudioDefinition(
      const eld::forge::DefinitionTarget& target,
      bool open);

  void submitStudioDefinition(
      const eld::forge::DefinitionDraft& value);

  void studioDefinitionHistory(const char* operation);
  void discoverSharedStudioAssets();
  void createSharedStudioAsset(
      const eld::forge::DefinitionTarget& target);


  void renderStudioAssetActions();
  void createStudioAsset(
      eld::forge::DefinitionFamily family,
      std::optional<std::uint16_t> source = std::nullopt);

  void saveStudioAssetDrafts();
  void restoreStudioAssetDrafts(
      const std::filesystem::path& directory);

  void publishStudioAssetDrafts(
      const std::filesystem::path& destination,bool omitUncommittedModels=false);

  std::array<char, 1024> studioRestorePath_{};
  std::array<char, 1024> studioPublishPath_{};

  std::uint64_t studioDraftSerial_ = 0;
  std::vector<CacheSelection> studioCreatedAssets_;

  std::optional<std::uint16_t> studioModelPicker(
      const char* label);

  std::array<char, 256> studioModelSearch_{};
  AssetCatalog studioModelCatalog_;


  bool studioAnimationPicker(
      const char* label,
      std::optional<std::uint16_t>& value);

  std::array<char, 256> studioAnimationSearch_{};
  std::string studioAnimationStatus_;
  AssetCatalog studioAnimationCatalog_;


  std::map<std::string,
      std::unique_ptr<eld::forge::DefinitionSession>>
      studioDefinitionDrafts_;
  std::string studioDefinitionStatus_;
  std::array<char, 1024> studioDefinitionExport_{};

  void renderAnimationForge();
  void renderModelForge();
  void renderSharedModelForge(bool docked = false);
  void renderWorldDocumentUi();
  void renderSharedDraftMenu();
  std::set<std::string> editableRegionDocuments_;
  std::optional<std::string> studioRequestedModelDraft_;
  // Both native inspector and viewport route edits through the same shared model document.
  void requestComponentEditor(std::uint16_t model, eld::studio::Workspace workspace) {
    studioNewModelRequested_=false;
    studioRequestedPrimitive_.reset();
    studioRequestedModelDraft_.reset();
    studioRequestedNativeModel_=model;
    studio_.activate(workspace);
  }
  std::optional<std::uint16_t> studioRequestedNativeModel_;
  bool studioNewModelRequested_ = false;
  std::optional<eld::forge::PrimitiveKind> studioRequestedPrimitive_;
  std::string sharedModelName_;
  std::uint64_t sharedModelPreviewRevision_ = UINT64_MAX;
  void renderWorldForge();
  void refreshWorldDraft();
  void updateWorldEditor();
  void renderWorldEditorToolbar();
  void openSelectedWorldDraft();
  void resetAnimationView();

  void startAnimationView(const std::optional<std::uint16_t> &sequenceId);

  void rebuildAnimationFrame();

  void rebuildAnimationPreviewUses();

  bool activateAnimationPreviewUse(std::size_t previewIndex);

  void selectNextNpcWithProjectile();

  void selectNextWearableItem();

  void renderNpcAnimationControls();
  void renderItemAnimationControls();
  void renderLocationAnimationControls();
  void renderSpotAnimationControls();
  void renderAnimationControls();
  void renderAnimationPlayerHud();
  void clearNpcActionView();

  void startNpcActionView(
      const eld::animation::presentation::AnimationBinding &binding);

  void startItemActionView(
      const eld::animation::presentation::AnimationBinding &binding);

  void appendActionEffects(
      const eld::animation::presentation::AnimationBinding &binding);

  void showItemInventoryView();

  void showItemEquippedView(eld::graphics::AppearanceGender gender);

  void rebuildNpcActionEffect(std::size_t effectIndex);

  void updateNpcActionEffects(std::uint64_t deltaMilliseconds);

  void ensureActionTargetMarker();
  void ensureActionGrid();

  bool placeActionTargetFromViewport(float mouseX, float mouseY);

  void faceNpcTowardActionTarget();

  void renderManualNpcActionComposer();

  std::filesystem::path sourceCachePath_;
  AssetBrowser assetBrowser_;
  bool explorerCatalogView_ = true;

  std::filesystem::path assetCatalogPath() const {
    return sourceCachePath_.parent_path() /
        (sourceCachePath_.filename().string() +
         ".asset-catalog.txt");
  }

  eld::asset::Assets assets_;
  bool explorerPanelOpen_ = true;
  bool cacheReloadRequested_ = false;
  std::string cacheReloadStatus_;

  eld::audio::MidiPlayer midiPlayer_;

  eld::graphics::AnimationPlayer animationPlayer_;
  std::optional<std::uint16_t> animationSequenceId_;
  eld::graphics::ModelAnimator modelAnimator_;

  enum class AnimationTargetKind { None, Npc, Item, Location, SpotAnimation };

  eld::animation::presentation::AnimationPresentationCatalog
      animationPresentationCatalog_;

  AnimationTargetKind animationTargetKind_ = AnimationTargetKind::None;

  struct NpcActionEffectState {
    eld::animation::presentation::AnimationEffectBinding binding;
    eld::spot_animation::SpotAnimationDefinition definition;
    eld::assets::model::Model sourceMesh;

    std::unique_ptr<eld::graphics::AnimationPlayer> player;

    std::shared_ptr<const eld::render::RenderModel> model;

    std::uint64_t elapsedMilliseconds = 0;
  };

  std::vector<NpcActionEffectState> npcActionEffects_;

  std::optional<eld::animation::presentation::AnimationBinding>
      activeNpcAction_;

  std::optional<eld::animation::presentation::AnimationBinding>
      activeItemAction_;

  enum class ItemViewMode : std::uint8_t {
    Inventory,
    MaleEquipped,
    FemaleEquipped
  };

  ItemViewMode itemViewMode_ = ItemViewMode::Inventory;

  std::shared_ptr<const eld::render::RenderModel> actionTargetModel_;

  std::shared_ptr<const eld::render::RenderModel> actionGridModel_;

  eld::math::Vec3 actionTargetWorld_{220.0f, 0.0f, 0.0f};

  bool showActionGrid_ = false;
  bool placeActionTargetOnClick_ = false;

  bool lockNpcFacingToActionTarget_ = true;

  float actionViewArcHeight_ = 70.0f;
  float actionViewSourceHeight_ = 60.0f;

  eld::animation::presentation::AnimationAction manualActionAction_ =
      eld::animation::presentation::AnimationAction::Attack;

  int manualActionSequenceId_ = -1;
  int manualActionSpotAnimationId_ = -1;
  bool manualActionProjectile_ = true;
  int manualActionDelayMilliseconds_ = 0;
  int manualActionDurationMilliseconds_ = 700;

  std::optional<eld::assets::model::Model> animationSource_;

  std::map<std::pair<std::optional<std::uint16_t>, std::size_t>, std::shared_ptr<const eld::render::RenderModel>>
      animationModels_;

  std::uint64_t lastAnimationUpdateMs_ = 0;

  eld::graphics::AnimationLibrary animationLibrary_;

  eld::graphics::TextureLibrary textureLibrary_;

  eld::graphics::ModelLibrary modelLibrary_;

  SDL_Renderer* thumbnailRenderer_ = nullptr;
  std::map<eld::asset::AssetIdentity, SDL_Texture*> thumbnails_;
  // Overlay textures are separate from immutable native thumbnails.
  std::map<std::uint16_t,SDL_Texture*> projectTexturePreviews_;
  std::uint64_t projectTexturePreviewChange_ = UINT64_MAX;
  std::string projectTexturePreviewProject_;
  int thumbnailBudget_ = 0;

  SDL_Texture* assetThumbnail(
      eld::asset::AssetIdentity identity);

  SDL_Texture* assetThumbnail(std::uint16_t id) {
    return assetThumbnail({
        eld::asset::AssetKind::Location, id});
  }
  void clearAssetThumbnails();

  eld::studio::EditorSession studio_;
  eld::studio::SceneHierarchy sceneHierarchy_;
  bool assetCanvasBrowser_ = false;
  bool assetCanvasInspector_ = false;

  bool inspectingNativeDocument_ = false;
  static constexpr bool compactLayout_ = true;
  bool immersiveLayout_ = false;
  bool compactHierarchy_ = false;
  bool compactInspector_ = false;
  bool compactLibrary_ = false;

  float navigationRatio_ = 0.17f;
  float inspectorRatio_ = 0.21f;
  float libraryRatio_ = 0.32f;

  std::filesystem::path studioSettingsPath() const;
  void loadStudioSettings();
  void saveStudioSettings() const;
  void renderStudioProjectMenu();
  bool studioPlayRequested_ = false;

  CacheExplorerState state_;
  CacheTreeBuilder treeBuilder_;

  CacheTreePanel treePanel_;
  ViewportPanel viewportPanel_;
  AssetDetailsPanel detailsPanel_;

  std::unique_ptr<eld::forge::ImageSession> imageSession_;
  std::array<char, 512> imageRecipePath_{};
  std::array<char, 512> imageExportPath_{};
  std::array<int, 4> imageSelectionBounds_{0, 0, 1, 1};
  std::array<float, 4> imageFillColour_{1, 1, 1, 1};
  float imageBrightness_ = 0;
  int imagePreviewKind_ = 1;
  bool definitionForgeOpen_ = false;
  int definitionNewFamily_ = 0;
  std::array<char, 1024> definitionRecipePath_{};
  std::vector<char> definitionFields_;
  std::string definitionForgeStatus_;
  std::unique_ptr<eld::forge::DefinitionSession> definitionSession_;
  bool imageForgeOpen_ = false;
  bool animationForgeOpen_ = false;
  std::unique_ptr<eld::forge::animation::FrameSession> animationSession_;
  std::array<char, 512> animationRecipePath_{};
  std::string animationForgeStatus_;
  bool imageQuantize_ = false;
  std::string imageForgeStatus_;
  std::unique_ptr<eld::forge::ModelSession> modelSession_;
  std::optional<eld::forge::ModelAnimationPreview> modelAnimationPreview_;
  std::size_t modelAnimationClip_ = 0;
  std::array<char, 512> modelRecipePath_{};
  bool worldForgeOpen_ = false;
  bool isolatedWorldCopy_ = false;
  std::unique_ptr<eld::forge::WorldInspection> worldSession_;
  eld::forge::LiveServiceHost* authoringHost_ = nullptr;
  bool sharedDraftOpen_ = false;
  std::string sharedSession_;
  std::string sharedDraft_;
  std::uint64_t sharedRevision_ = 0;
  std::uint64_t sharedPreviewRevision_ = 0;
  std::optional<std::uint16_t> sharedRenderedRegion_;

  void updateSharedWorld();
  void openSharedWorld();
  std::string worldForgeStatus_;
  std::array<char, 1024> worldRecipePath_{};
  std::array<int, 4> worldEditArea_{0, 0, 1, 1};
  int worldEditOperation_ = 0;
  int worldEditValue_ = 1;
  int worldEditDefinition_ = 0;
  int worldEditTurn_ = 0;
  std::array<int, 2> worldTranslation_{};

  bool modelForgeOpen_ = false;
  bool modelQuantize_ = false;
  std::string modelForgeStatus_;
  std::string lastSelectedKey_;
};

} // namespace eld::elforge
