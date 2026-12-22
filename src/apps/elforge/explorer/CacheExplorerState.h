#pragma once

#include <filesystem>
#include <functional>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "explorer/CacheSelection.h"
#include "editor/EditorSession.h"
#include "explorer/tree/CacheTreeNode.h"
#include "export/AnimationExporter.h"
#include "inspection/AnimationInspector.h"
#include "views/map/MapViewState.h"
#include "authoring/terrain/TerrainStrokeGesture.h"
#include "authoring/terrain/SurfacePaintGesture.h"
#include "authoring/transform/NpcScaleGesture.h"

#include "midi/MidiData.h"
#include "views/animation/AnimationViewState.h"
#include "views/midi/MidiViewState.h"

#include "definition/floor/FloorDefinition.h"
#include "font/BitmapFont.h"
#include "definition/identity_kit/IdentityKitDefinition.h"
#include "image/RgbaImage.h"
#include "explorer/ImageCanvasView.h"
#include "render/texture/Texture.h"
#include "widget/WidgetDefinition.h"
#include "definition/item/ItemDefinition.h"
#include "definition/location/LocationDefinition.h"
#include "definition/message/MessageDefinition.h"
#include "definition/message_animation/MessageAnimationDefinition.h"
#include "assets/model/Model.h"
#include "appearance/NpcAppearanceBuilder.h"
#include "definition/npc/NpcDefinition.h"
#include "definition/parameter/ParameterDefinition.h"
#include "definition/sequence/SequenceDefinition.h"
#include "definition/spot_animation/SpotAnimationDefinition.h"
#include "definition/varbit/VarbitDefinition.h"
#include "definition/varp/VarpDefinition.h"

#include "render/camera/Camera.h"
#include "render/scene/Transform.h"

namespace eld::elforge {

enum class ViewportGizmoMode : std::uint8_t { Move, Rotate, Scale };

struct PresentationRenderObject {
  std::shared_ptr<const eld::render::RenderModel> model;
  eld::render::Transform transform;
};

// Coordinates are local to the displayed region. Plane is the source layer.
struct MapTileSelection {
  std::size_t plane = 0;
  int x = 0;
  int y = 0;
};

// Gameplay homes use effective world planes, not native terrain source layers.
struct GameplaySpawnKey {
    std::uint32_t npc=0;
    world::TilePosition tile;
    bool operator==(const GameplaySpawnKey&) const = default;
};
struct GameplaySpawnMarker {
    GameplaySpawnKey key;
    std::string label;
    int facing=4, wander=0, leash=4;
};
struct GameplaySpawnGesture {
    GameplaySpawnKey from;
    std::uint64_t revision=0;
    bool duplicate=false;
    bool placement=false;
    int facing=4;
};
struct GameplaySpawnDrop {
    GameplaySpawnGesture gesture;
    world::TilePosition destination;
};

enum class WorldEditorTool {
    Select,
    Raise,
    Lower,
    Flatten,
    Smooth
};

struct WorldEditorState {
    bool enabled = false;
    WorldEditorTool tool = WorldEditorTool::Select;

    forge::TerrainBrush brush;
    TerrainStrokeGesture gesture;

    std::optional<MapTileSelection> hoveredTile;
    std::optional<std::uint16_t> strokeRegion;
    std::optional<forge::TerrainStroke> pendingStroke;

    forge::EditGeneration generation = 0;

    bool livePreviewVisible = false;
    std::size_t previewDabCount = 0;
    double lastPreviewTime = 0;


    bool draftOpen = false;
    std::vector<std::uint16_t> editableRegions;
    bool undoRequested = false;
    bool redoRequested = false;

    std::string status;
};

struct CacheExplorerState {
  std::filesystem::path outputDirectory;

  std::filesystem::path exportPath(const std::filesystem::path& path) const {
    if (outputDirectory.empty()) return path;
    return outputDirectory / (*path.begin() == "exports" ? path.lexically_relative("exports") : path);
  }

  eld::render::Camera camera;
  eld::render::Transform modelTransform;

  int viewportX = 0;
  int viewportY = 0;
  int viewportWidth = 1;
  int viewportHeight = 1;

  // Viewport-editor presentation state. These are tooling controls, not
  // model/cache data.
  ViewportGizmoMode viewportGizmoMode = ViewportGizmoMode::Rotate;

  std::optional<std::uint32_t> studioSelectedMesh;
  int studioElementKind = 2;
  bool studioElementMode = false;
  bool studioBoxSelect = false;
  int studioGeometryAction = 0;
  std::vector<std::uint32_t> studioElements;
  std::uint64_t studioElementRevision = 0;
  struct ModelMove {
    std::string key;
    std::uint32_t mesh;
    std::uint64_t revision;
    eld::math::Vec3 offset;
    ViewportGizmoMode mode = ViewportGizmoMode::Move;
    eld::math::Vec3 pivot{};
    std::vector<std::uint32_t> vertices;
  };
  std::optional<ModelMove> studioPendingMove;
  std::shared_ptr<const eld::render::RenderModel> studioDragPreview;
  std::uint64_t studioModelRevision = 0;
  bool studioMoveAllowed = false;
  // Explorer appearance gesture: separate from the shared-model geometry draft.
  struct NpcScaleTarget {
    std::string key;
    std::uint64_t revision;
    NpcScaleValues values;
    bool operator==(const NpcScaleTarget&) const = default;
  };
  std::optional<NpcScaleTarget> npcScaleTarget;
  std::optional<NpcScaleTarget> npcScalePreview;
  std::optional<NpcScaleTarget> npcPendingScale;
  // A pick belongs to one displayed occurrence. Model ID alone is ambiguous
  // when a definition contains the same reference more than once.
  struct NpcComponentRequest {
    std::string key;
    std::uint16_t slot, modelId;
    bool dialogueHead, materials;
    std::optional<std::uint32_t> face;
    std::shared_ptr<const eld::render::Pose> pose;
    std::shared_ptr<const eld::render::RenderModel> model;
    std::optional<std::uint64_t> projectRevision;
  };
  std::optional<NpcComponentRequest> npcComponentRequest;
  std::optional<std::uint64_t> npcComponentProjectRevision;
  std::optional<eld::graphics::NpcSurface> npcHoveredSurface;
  bool npcHoverChanged = false;
  std::optional<std::uint16_t> npcInspectorHoveredSlot;
  std::function<std::string(std::uint16_t)> npcModelLabel;

  void requestNpcComponent(std::uint16_t slot, std::uint16_t modelId, bool dialogueHead,
                           bool materials = false, std::optional<std::uint32_t> face = {}) {
    npcComponentRequest = NpcComponentRequest{
        selection.key, slot, modelId, dialogueHead, materials, face,
        activePose, activeRenderModel, npcComponentProjectRevision};
  }
  // Shared selection gesture state belongs to this editor instance.
  struct SharedTransformDrag {
    ModelMove move;
    struct ScreenVector { float x, y; };
    ScreenVector mouse, direction;
    eld::math::Vec3 axis, worldAxis, center;
    float unitsPerPixel;
    float angle = 0.f;
    std::optional<eld::math::Vec3> previousRadial;
    std::optional<NpcScaleTarget> npc;
    bool uniform = false;
  };
  std::optional<SharedTransformDrag> sharedTransformDrag;
  bool studioGeometryTools = false;
  bool explorerGeometryAvailable = false;
  bool explorerRecolorAvailable = false;
  bool viewerColorPick = false;
  std::optional<std::uint16_t> viewerPickedColor;
  std::optional<ViewportGizmoMode> explorerGeometryRequest;
  bool npcScaleTool = false;
  bool npcScaleCanStart = false;
  bool readOnlyViewer = false;
  bool viewerAutoOrbit = false;
  int viewerSelectedFace = -1;
  std::vector<std::uint32_t> viewerHighlightedFaces;
  float viewerHighlightColor[3] = {.15f,.85f,1.f};
  float viewerHighlightOpacity = .20f;
  bool viewerHighlightEnabled = true;
  bool showViewportGizmo = true;
  bool showEditorGrid = true;

  // Editor camera orbit state. This is independent from modelTransform:
  // the model moves through the world, while the camera moves around it.
  eld::math::Vec3 viewportCameraPivot{0.0f, 0.0f, 0.0f};

  float viewportCameraDistance = 650.0f;

  CacheSelection selection;
  CacheTreeNode rootNode;

  std::string assetDumpStatus;
  std::string assetPreviewError;

  std::optional<AnimationInspection> activeAnimation;
  AnimationViewState animationView;
  std::string animationDumpStatus;
  std::string animationExportStatus;
  bool animationExportAllRequested = false;

  std::shared_ptr<const eld::midi::MidiData> activeMidi;
  std::string midiExportStatus;
  MidiViewState midiView;

  std::optional<MapViewState> activeMap;
  WorldEditorState worldEditor;
  bool studioWorldCanvas = false;
  bool compactWorldCanvas = false;
  eld::studio::Tool studioTool = eld::studio::Tool::Select;

  struct WorldClick {
    std::uint16_t region;
    forge::EditGeneration generation;
    eld::studio::Tool tool;
    std::optional<MapTileSelection> tile;
    std::optional<std::size_t> object;
    std::optional<std::uint16_t> asset = std::nullopt;
    bool duplicate = false;
    std::optional<SurfacePaintGesture> paint;
    int rotation = 0;
    int shape = 10;
  };

  std::optional<WorldClick> worldClick;
  std::optional<WorldClick> objectDrag;
  std::optional<SurfacePaintGesture> paintStroke;
  forge::SurfaceOperation paintOperation = forge::SurfaceOperation::PaintUnderlay;
  int paintRadius = 2;
  int paintMaterial = 0;

  std::optional<std::uint16_t> previewAsset;
  std::vector<eld::render::RenderObject> placementPreview;
  int previewWidth = 1;
  int previewLength = 1;
  int previewShape = -1;
  int previewRotation = -1;
  int placementShape = 10;
  std::optional<std::size_t> positionOrdinal;
  int placementPosition[3]{};
  int placementRotation = 0;
  std::string mapViewError;

  std::size_t mapPlane = 0;
  bool mapShowTerrain = true;
  bool mapShowLocs = true;
  float mapYaw = 0.75f;
  float mapPitch = 0.62f;
  float mapDistance = 82.0f;
  bool mapViewportDirty = true;

  bool gameplaySpawnMode=false;
  bool gameplaySpawnOwned=false;
  std::uint64_t gameplaySpawnRevision=0;
  std::vector<GameplaySpawnMarker> gameplaySpawnMarkers;
  std::optional<GameplaySpawnKey> gameplaySpawnSelection;
  std::optional<GameplaySpawnGesture> gameplaySpawnGesture;
  std::optional<GameplaySpawnDrop> gameplaySpawnDrop;
  std::optional<world::TilePosition> gameplaySpawnDestination;
  std::optional<MapTileSelection> selectedMapTile;
  std::optional<std::size_t> selectedMapLocationOrdinal;

  std::optional<eld::assets::model::Model> activeModel;

  std::shared_ptr<const eld::render::RenderModel> activeRenderModel;
  std::shared_ptr<const eld::render::Pose> activePose;

  std::vector<PresentationRenderObject> presentationObjects;

  std::shared_ptr<const eld::render::Texture> activeTexture;
  std::optional<ImageCanvasView> imageCanvas;
  // Keep the source document key stable when editing appended sprite frames.
  std::optional<std::uint16_t> displayedSpriteFrame;

  std::optional<eld::graphics::RgbaImage> activeSpritePreview;
  std::optional<eld::graphics::RgbaImage> activeImage;
  std::shared_ptr<const eld::font::BitmapFont> activeFont;
  std::optional<eld::floor::FloorDefinition> activeFloor;
  std::optional<eld::identity_kit::IdentityKitDefinition> activeIdentityKit;

  std::shared_ptr<const eld::location::LocationDefinition> activeLocation;

  std::shared_ptr<const eld::npc::NpcDefinition> activeNpc;

  std::optional<eld::item::ItemDefinition> activeItem;

  std::optional<eld::sequence::SequenceDefinition> activeSequence;

  struct SpotAnimationSelection {
    std::uint16_t id;
    eld::spot_animation::SpotAnimationDefinition definition;
  };
  std::optional<SpotAnimationSelection> activeSpotAnimation;

  std::optional<eld::varp::VarpDefinition> activeVarp;

  std::optional<eld::varbit::VarbitDefinition> activeVarbit;

  std::optional<eld::parameter::ParameterDefinition> activeParameter;

  std::optional<eld::message::MessageDefinition> activeMessage;

  std::optional<eld::message_animation::MessageAnimationDefinition>
      activeMessageAnimation;

  std::optional<eld::interface::WidgetDefinition> activeInterface;

  std::string activeInterfaceDump;

  std::unordered_map<std::string, bool> expandedNodes;
};

} // namespace eld::elforge
