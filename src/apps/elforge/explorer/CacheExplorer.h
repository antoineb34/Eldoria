#pragma once

#include "views/model/UvViewPanel.h"
#include "views/model/ModelEditingTools.h"
#include "explorer/raw/HexInspector.h"
#include "authoring/definition/DefinitionTransaction.h"
#include "explorer/ExplorerPreferences.h"
#include "explorer/SequenceTimeline.h"
#include "explorer/WorldInspector.h"
#include "explorer/ProjectResources.h"
#include "editor/GameplayNpcForm.h"
#include "editor/GameplayItemForm.h"
#include "inspection/RelationshipsPanel.h"
#include "inspection/ReferencePanel.h"


#include "explorer/catalog/AssetBrowser.h"

#include "inspection/WorldInspection.h"
#include "live/LiveService.h"
#include "world/PlaytestSnapshot.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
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
#include "editor/FollowSession.h"
#include "observation/LiveObservation.h"
#include "editor/DocumentPresentation.h"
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
#include "explorer/ImageCanvas.h"
#include "explorer/FrameEditor.h"
#include "definition/DefinitionSession.h"
#include "model/ModelSession.h"


namespace eld::elforge {

struct AssetActionDialog;

class CacheExplorer {
public:
  CacheExplorer(const std::filesystem::path& cache, const std::filesystem::path& animationBindings, std::filesystem::path output);

  bool initialize();
  void shutdown();

  void handleEvent(const SDL_Event &event);

  void update();
  void renderUi();
  void renderCacheExplorerUi();
  void setGameplayContext(std::string world, std::string profile) {
    gameplayWorld_ = std::move(world);
    gameplayProfile_ = std::move(profile);
  }
  const std::string& gameplayWorld() const { return gameplayWorld_; }
  const std::string& gameplayProfile() const { return gameplayProfile_; }

  void openPlaytestTab(std::uint64_t id, std::string label);
  void closePlaytestTab(std::uint64_t id) { closeDocumentTab(playtestKey(id)); }
  std::optional<std::uint64_t> activePlaytestTab() const {
    if (studioRequestedNativeModel_ || studioRequestedModelDraft_) return std::nullopt;
    return playtestId(state_.selection.key);
  }
  std::vector<std::uint64_t> takeClosedPlaytests() {
    return explorerTabs_.takeClosedPlaytests();
  }
  void setPlaytestRenderer(std::function<void(std::uint64_t)> render) {
    renderPlaytest_ = std::move(render);
  }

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
  DocumentTabs explorerTabs_;
  ReferencePanel references_;
  void pinCurrentDocument();
  void browseCurrentDocument();
  void beginModelRequest(eld::studio::Workspace context);
  void cancelModelRequest();
  void selectFollowDocument(const CacheSelection& selection);
  void leaveFollowDocument();
  void attachLiveObservation(LiveObservation* observation);
  void resumeFollow();
  void detachFollow();
  bool followingAgent() const { return follow_.active.has_value(); }
  struct DocumentSaveState {
      bool managed=false, dirty=false, collaboratorEdited=false, owned=false;
      std::uint64_t revision=0;
  };
  std::map<std::string,DocumentSaveState> documentSaveStates_;
  std::uint64_t documentCommitRevision_ = 0;
  std::map<std::uint16_t,std::string> mapDocumentNames_;
  unsigned pendingHandoffCount_ = 0;
  std::optional<std::string> documentDraftName(const CacheSelection& selection) const;
  const char* documentDraftStatus(const std::string& name) const;
  void refreshDocumentSaveStates();
  void saveCurrentDocument();
  bool discardDocument(const CacheSelection& selection, std::uint64_t expectedRevision, bool abandonEntire = false);
  struct PendingDraftClose {
    CacheSelection selection;
    std::string name;
    std::uint64_t revision;
    bool owned;
    bool collaboratorEdited;
  };
  std::optional<PendingDraftClose> pendingDraftClose_;
  bool openDraftCloseDialog_ = false;
  std::string draftCloseError_;
  void requestDraftClose(const CacheSelection& selection);
  void closeDocumentTab(const std::string& key);
  bool explorerBinaryVisible_ = false;
  bool explorerNavigationOpen_ = true;
  bool explorerInspectorOpen_ = true;
  std::array<char,128> explorerPropertySearch_{};
  struct ModelDocumentView {
    eld::studio::Workspace workspace = eld::studio::Workspace::Modeling;
    std::optional<std::uint32_t> mesh, clip;
    std::uint64_t elementRevision = 0, clipRevision = UINT64_MAX;
    std::vector<std::uint32_t> elements;
    bool elementMode = false, boxSelect = false, binary = false;
    int elementKind = 2;
    ViewportGizmoMode gizmo = ViewportGizmoMode::Move;
    std::optional<DocumentPlayback> resumeClip;
    int clipBinding = -1;
    std::string clipCheckKey, clipCheckResult;
    std::optional<std::uint32_t> sections;
    ModelEditingTools tools;
    float uvZoom = 1.f;
    ImVec2 uvPan{};
  };
  ModelDocumentView modelView_;
  SequenceTimeline sequenceTimeline_;
  struct AnimationPreviewOptions {
    int modelId = -1;
    std::string frameDraft;
    bool operator==(const AnimationPreviewOptions&) const = default;
  } animationOptions_;
  struct ExplorerDocumentView {
    AnimationPreviewOptions animationOptions;
    SequenceTimeline timeline;
    int nativeFrameId = -1;
    eld::math::Vec3 position, rotation, pivot, mapOffset;
    eld::render::Transform modelTransform;
    float distance;
    bool orbit;
    std::size_t plane;
    float mapYaw, mapPitch, mapDistance;
    std::optional<MapTileSelection> tile;
    std::optional<world::TilePosition> spawnDestination;
    std::optional<GameplaySpawnKey> selectedSpawn;
    std::string spawnScope;
    std::optional<std::size_t> location;
    std::vector<eld::studio::ObjectSelection> placements;
    std::string worldDraft;
    std::uint64_t worldRevision = 0;
    std::optional<DocumentPlayback> playback;
    std::optional<std::uint16_t> sequence;
    std::size_t previewUse = 0, selectedSequence = 0;
    bool animationDetails = true;
    std::array<char,128> search{};
    std::uint32_t sections = 1;
    bool binary = false;
    TextureViewOptions texture;
    UvViewPanel uv;
    ModelDocumentView model;
  };
  std::optional<std::uint32_t> initialExplorerSections_;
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

    rememberExplorerDocument();
    if (explorerDisplayedKey_ != state_.selection.key) explorerDisplayedKey_.clear();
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

  std::optional<eld::world::TerrainLayerPosition> selectedWorldTile() const;
  std::optional<eld::world::TilePosition> selectedPlayTile() const;
  bool viewingMap() const { return state_.selection.type == CacheTreeNodeType::MapRegion; }
  bool hasWorldDraft() const {
    return authoringHost_ ? sharedDraftOpen_ : bool(worldSession_);
  }

  void attachAuthoringHost(eld::forge::LiveServiceHost* host) {
    if (authoringHost_ == host) return;
    if (authoringHost_) flushDefinitionTransaction(true);
    authoringHost_ = host;
    projectRevision_.reset();
  }

  struct PlaytestIssue {
    std::string draft;
    std::string reason;
  };
  struct PlaytestReview {
    std::unique_ptr<eld::forge::PlaytestSnapshot> snapshot;
    std::vector<PlaytestIssue> omittedDrafts;
    nlohmann::json gameplay = nlohmann::json::object();
    std::uint64_t nativeRevision = 0;
    bool committed = false;
  };
  // The caller must review omitted changes before starting a partial playtest.
  PlaytestReview preparePlaytestSnapshot(const std::filesystem::path& source,
                                         bool committed, const std::string& profile,
                                         std::uint64_t previewId = 0, const std::string& agent = {});

  void openPlaytestDraft(const std::string& name);

  void prepareViewport(SDL_Renderer *renderer);

  void renderViewport(SDL_Renderer *renderer);

private:
  std::function<void(std::uint64_t)> renderPlaytest_;
  void handleSelectionChanged();
  void loadSelectionPreview();
  void reloadCacheViews();
  void checkExportDestination(const std::filesystem::path& destination) const;
  void refreshProjectView();
  void invalidateProjectViews();
  eld::asset::Assets& projectAssets() { return project_ ? project_->assets : assets_; }
  eld::graphics::ModelLibrary& projectModels() { return project_ ? project_->models : modelLibrary_; }
  eld::graphics::TextureLibrary& projectTextures() { return project_ ? project_->textures : textureLibrary_; }
  eld::graphics::AnimationLibrary& projectAnimations() { return project_ ? project_->animations : animationLibrary_; }
  // Auxiliary asset presenters use the active native document and Forge revisions.
  struct AuxiliaryDocument {
      std::string name;
      eld::forge::CommandTarget target;
      CacheSelection selection;
      std::uint64_t revision=0, previewRevision=UINT64_MAX;
      bool fresh=false, delivered=false, canUndo=false, canRedo=false;
      int previewMode=1, modelId=-1;
      ImageCanvas canvas;
      std::array<char,512> exportPath{};
      FrameEditor frameEditor;
      std::string status;
  };
  std::map<std::string,AuxiliaryDocument> auxiliaryDocuments_;
  // Native images and frame sets stay local until the first accepted edit.
  AuxiliaryDocument frameSource_;
  std::unique_ptr<eld::forge::animation::FrameSession> frameSourceSession_;
  AuxiliaryDocument imageSource_;
  std::unique_ptr<eld::forge::ImageSession> imageSourceSession_;
  std::optional<PixelGesture> pixelGesture_;
  void renderImageCanvas(AuxiliaryDocument&, ImVec2 origin, ImVec2 extent);
  void prepareImageCanvas(AuxiliaryDocument&, const eld::forge::ImageSession&);
  std::shared_ptr<const eld::graphics::RgbaImage> canvasPixels_;
  eld::forge::ImageSelections canvasMasks_;
  std::string canvasMask_;
  bool canvasShowsMask_=false;
  std::string auxiliaryPreviewKey_;
  std::uint64_t auxiliaryPreviewRevision_=UINT64_MAX;
  int auxiliaryPreviewMode_=-1, auxiliaryPreviewModel_=-2;
  std::optional<eld::forge::CommandTarget> auxiliaryTarget(const CacheSelection&) const;
  void selectAuxiliaryDraft(const std::string&,const eld::forge::CommandTarget&);
  void selectAuxiliaryDraft(eld::forge::live::Workspace&, const std::string&, const nlohmann::json& target);
  CacheSelection bindDefinitionDraft(const std::string& name, const eld::forge::DefinitionSession& document);
  void prepareAuxiliaryDocument();
  bool renderAuxiliaryInspector();
  void renderAuxiliaryDraftMenu(eld::forge::live::Workspace&);
  void refreshAuxiliaryBinary();
  void renderImageDocument(eld::forge::live::Workspace&, AuxiliaryDocument&);
  void renderFrameDocument(eld::forge::live::Workspace&, AuxiliaryDocument&);
  void applyAuxiliaryCommands(eld::forge::live::Workspace&,AuxiliaryDocument&,std::vector<eld::forge::Command>);
  void auxiliaryHistory(eld::forge::live::Workspace&,AuxiliaryDocument&,const char*);
  void renderAuxiliaryPlayback();
  void prepareFramePreview(AuxiliaryDocument&, const eld::assets::animation::FrameSet&);
  void renderAnimationModelPicker(int& modelId);
  void previewAnimationModel(int modelId, bool focus);
  void prepareSequencePreview(const eld::sequence::SequenceDefinition&, eld::forge::live::Workspace*);
  void renderSequencePreview(const eld::sequence::SequenceDefinition&, eld::forge::live::Workspace* = nullptr);
  struct SequencePreview {
    eld::sequence::SequenceDefinition definition;
    AnimationPreviewOptions options;
    std::optional<std::uint64_t> frameRevision;
    std::optional<std::uint64_t> projectRevision;
  };
  std::optional<SequencePreview> sequencePreview_;
  std::string animationPreviewStatus_;
  std::string animationPoseError_;
  void renderDefinitionForge();
  void renderStudioAssetInspector();
  void renderGameplayInspector();
  void refreshGameplaySpawnView();
  void renderGameplaySpawnInspector();
  bool changeGameplaySpawnProfile(const char* action, std::optional<std::uint64_t> revision,
                                  nlohmann::json extra=nlohmann::json::object());
  nlohmann::json gameplaySpawnView_;
  std::string gameplaySpawnScope_, gameplaySpawnStatus_;
  std::uint32_t gameplaySpawnNpc_=0;
  int gameplaySpawnFacing_=4;
  GameplayConfirmation gameplaySpawnConfirmation_;

  std::string gameplayWorld_ = "eldoria", gameplayProfile_ = "oakwatch";
  std::vector<std::string> gameplayProfiles_;
  GameplayConfirmation gameplayConfirmation_;
  std::map<std::string, GameplayNpcForm> gameplayForms_;
  std::map<std::string, GameplayItemForm> gameplayItemForms_;
  std::map<std::string, std::uint32_t> gameplaySelectedBinding_;
  std::map<std::string, std::int64_t> gameplayNewIds_;
  std::string gameplayInspectorStatus_;
  void renderExplorerDefinitionEditor();
  void prepareExplorerDefinition();
  bool renderAssetCommit(eld::forge::live::Workspace& workspace,const std::string& name,
                         std::uint64_t revision,bool enabled,std::string& status, const nlohmann::json* options=nullptr,
                         bool canCommit=true);
  std::optional<std::string> newDefinitionModelPrompt_;
  struct DefinitionModelPickerState {
    std::string identity, field;
    std::size_t index=0;
    std::array<char,96> search{},npcSearch{};
    std::optional<std::uint16_t> sourceNpc;
  } explorerModelPicker_;
  std::optional<DefinitionModelPickerState> npcReplacement_;
  std::map<std::uint16_t,eld::graphics::NpcModelOverrides> npcOverrides_;
  const eld::graphics::NpcModelOverrides& npcOverrides(int id) const;
  struct NpcComponentDialog {
    CacheExplorerState::NpcComponentRequest pick;
    bool shared = false;
    std::string error;
    std::vector<std::string> references;
    std::string coverage;
  };
  struct PendingNpcModel {
    std::string draft;
    std::uint64_t revision;
    std::optional<std::uint32_t> nativeFace;
    eld::studio::Workspace context;
  };
  std::optional<NpcComponentDialog> npcComponentDialog_;
  std::optional<PendingNpcModel> pendingNpcModel_;
  std::map<std::uint16_t,std::string> npcModelKeys_;
  std::string npcModelAlias(std::uint16_t id);
  void chooseNpcComponent(bool materials, std::optional<std::uint16_t> model = {});
  void renderNpcComponentDialog();
  void openNpcModel(const NpcComponentDialog& dialog);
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

  std::array<char, 1024> studioRestorePath_{};

  // Capture the revisions the user reviewed. A later edit must be rejected
  // by Forge, never folded silently into this selection.
  struct ProjectReview {
      struct Member {
          std::string name, description;
          std::uint64_t revision = 0;
          bool world = false, selected = false;
          std::string family;
          std::uint64_t generation = 0;
          std::shared_ptr<const nlohmann::json> options;
      };
      std::uint64_t revision = 0, change = 0;
      bool available = false, canCompensate = false, readyForRelease = false;
      std::string latest, undoTarget, message;
      std::size_t steps = 0;
      double planMiB = 0, maxPlanMiB = 0, journalMiB = 0, maxJournalMiB = 0;
      std::vector<Member> members;
      bool link = false;
      int anchor[3]{}, rotation = 0;
      char mesh[96] = {};
      std::shared_ptr<const nlohmann::json> scenes;
      std::shared_ptr<SDL_Texture> picture;
      std::string caption;
  } projectReview_;
  void refreshProjectReview();
  void renderProjectReview();
  void captureLinkedMap(std::uint64_t id, const std::string& map);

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

  void renderModelForge();
  void renderSharedModelForge(bool docked = false);
  void renderWorldDocumentUi();
  void renderSharedDraftMenu();
  void renderAssetActions();
  void submitAssetAction(AssetActionDialog& dialog);
  std::shared_ptr<AssetActionDialog> assetAction_;
  std::uint64_t documentChange_ = 0;
  std::optional<std::pair<std::uint16_t,std::uint64_t>> pendingAssetRegion_;
  std::set<std::string> editableRegionDocuments_;
  std::optional<std::string> studioRequestedModelDraft_;
  // Both native inspector and viewport route edits through the same shared model document.
  void requestComponentEditor(std::uint16_t model, eld::studio::Workspace workspace) {
    detachFollow();
    pinCurrentDocument();
    beginModelRequest(workspace);
    studioRequestedNativeModel_=model;
  }
  std::optional<std::uint16_t> studioRequestedNativeModel_;
  std::string sharedModelName_;
  std::uint64_t sharedModelPreviewRevision_ = UINT64_MAX;
  void renderWorldInspectorTools();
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
    return AssetCatalog::pathFor(sourceCachePath_);
  }

  // The source stays independent for native comparisons and standalone tools.
  eld::asset::Assets assets_;
  std::unique_ptr<ProjectResources> project_;
  std::optional<std::uint64_t> projectRevision_;
  std::string projectWarning_;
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
  // Keep the model picker’s texture uploads separate from the browser thumbnails.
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

  bool definitionForgeOpen_ = false;
  int definitionNewFamily_ = 0;
  std::array<char, 1024> definitionRecipePath_{};
  std::vector<char> definitionFields_;
  std::string definitionForgeStatus_;
  std::unique_ptr<eld::forge::DefinitionSession> definitionSession_;
  std::unique_ptr<eld::forge::ModelSession> modelSession_;
  std::optional<eld::forge::ModelAnimationPreview> modelAnimationPreview_;
  std::size_t modelAnimationClip_ = 0;
  std::array<char, 512> modelRecipePath_{};
  std::unique_ptr<eld::forge::WorldInspection> worldSession_;
  eld::forge::LiveServiceHost* authoringHost_ = nullptr;
  LiveObservation* liveObservation_ = nullptr;
  LiveObservationSnapshot followSnapshot_;
  FollowSession follow_;
  std::optional<FollowAuthority> followAuthority_;
  std::optional<std::array<int,3>> followTile_, pendingFollowTile_;
  std::string followMessage_;
  void observeFollowAuthority(const nlohmann::json& status);
  void updateFollow(eld::forge::live::Workspace&,const nlohmann::json& status);
  void renderFollowControls();
  void focusFollowRegion();
  bool renderObservedMessage();
  void transferAuthority(const FollowAuthority& claim, const std::string& assignee = {});
  bool sharedDraftOpen_ = false;
  std::string sharedSession_;
  std::string sharedDraft_;
  std::uint64_t sharedRevision_ = 0;
  std::uint64_t sharedPreviewRevision_ = 0;
  std::optional<std::uint16_t> sharedRenderedRegion_;

  void updateSharedWorld();
  void openSharedWorld();
  std::string worldForgeStatus_;
  WorldInspector worldInspector_;
  int worldEditValue_ = 0;

  bool modelForgeOpen_ = false;
  bool modelQuantize_ = false;
  std::string modelForgeStatus_;
  std::string lastSelectedKey_;
};

} // namespace eld::elforge
