#pragma once

#include <chrono>
#include <cstdint>

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "assets/Assets.h"
#include "interface/ClassicInterface.h"
#include "CameraController.h"
#include "Player.h"
#include "PlayerController.h"
#include "OnlineMovement.h"
#include "WorldScene.h"
#include "model/ModelData.h"
#include "world/region/Region.h"

#include "world/World.h"
#include "world/Pathfinder.h"
#include "map/WorldStreamer.h"
#include "map/PlacementRevisions.h"
#include "host/sdl/SdlOpenGLContext.h"

#include "model/ModelLibrary.h"
#include "model/WoodcuttingPresentation.h"
#include "GameplayInterfaceAdapter.h"
#include "texture/TextureSystem.h"

#include "render/backend/opengl/OpenGLRenderer.h"
#include "world/animation/AnimationState.h"
#include "render/scene/RenderScene.h"
#include "render/texture/TextureManager.h"

namespace eld::client {

class ClientSession;
class SceneryEditor;
class AuthoringStdio;

struct GameplayInput {
    std::function<std::optional<WorldTarget>(const WorldScene&, const eld::render::RenderScene&,
        const eld::world::TerrainOrigin&, InterfacePoint)> pickWorldTarget;
    std::function<bool(const GameplayIntent&)> submit;
};

class Client {
public:
    Client(ClientSession& server, bool online, const std::string& title, GameplayInput gameplay = {},
           const std::filesystem::path& cache = "cache",
           std::optional<eld::runtime::map::PlacementRevisions> workspace = std::nullopt,
           std::optional<eld::world::TilePosition> launchSpawn = std::nullopt);
    ~Client();

    int run(AuthoringStdio* authoring = nullptr);
    // The session adapter delivers complete server-tick views on the SDL thread.
    void applyGameplayUpdate(const ConfirmedGameplayUpdate& update);

private:
    friend class AuthoringStdio;

    void buildWorld(std::optional<eld::world::TilePosition> spawn = std::nullopt);

    void spawnPlayer(const eld::world::TilePosition& spawn);
    void movePlayer(int dx, int dy);

    void walkPlayerTo(const eld::world::TilePosition& destination);
    PlayerWalkResult walkOfflineTo(const eld::world::TilePosition& destination);

    void syncPlayerRenderObject();
    bool placePlayerObject(const Player& player, float groundOffset, eld::render::RenderObject& object);

    void syncCameraToPlayer();

    std::optional<eld::world::TilePosition>
    pickTerrainTile(
        float mouseX,
        float mouseY
    ) const;
    void selectTerrainTile(
        const eld::world::TilePosition& tile,
        bool interactable
    );

    void drawClickCross();
    std::optional<InterfacePoint> combatActorDrawableAnchor(const eld::protocol::CombatActorRef& actor) const;
    WorldSelection selectWorld(InterfacePoint pixel);
    void updateMouseSelection();
    void dispatch(InterfaceAction action, InterfacePoint point);

    void buildPlayerIdleAnimation(
        const eld::model::ModelData& appearance
    );

    void updatePlayerAnimation(float dt);

    void setPlayerWalking(bool walking);
    void updatePlayerMovement(float dt);


    struct RemotePlayer {
        RemoteMovement movement;
        std::uint32_t generation = 0;
        FacingDirection facing = FacingDirection::South;
        std::size_t sceneSlot = 0;
        eld::world::AnimationState animation;
        double animationRemainder = 0.0;
    };

    void reconcileServerPositions();
    void applySnapshot(const eld::protocol::WorldSnapshot& snapshot, std::uint32_t interactionSequence,
                       bool resetPrediction);
    bool meleeEnabled() const;
    bool skillingEnabled() const;
    SkillingRequests skillingRequests_;
    bool canWalkOnline() const;
    bool currentNpc(NpcRef ref) const;
    const eld::protocol::CombatPlayerState* combatPlayer(std::uint32_t playerId) const;
    bool receiveCombat(const eld::protocol::GameplayTick& tick);
    void prepareSkillingPlayerModels(const eld::model::ModelData& body);
    void prepareMeleePlayerModels(const eld::model::ModelData& body);
    std::optional<eld::graphics::ChopFrame> meleeFrame(std::uint32_t playerId, bool walking) const;
    void presentGameplayScene();
    std::optional<WorldTarget> pickGameplayTarget(
        const WorldScene& worldScene, const eld::render::RenderScene& scene, InterfacePoint pixel) const;
    std::optional<eld::graphics::ChopFrame> workFrame(std::uint32_t playerId) const;
    void correctLocalPlayer();
    void submitOnlineWalk(OnlineMovement::WalkIntent intent);
    bool dispatchOnlineWalk();
    bool startOnlineStep(bool allowPrediction = true);
    void updateRemoteRoster(const std::vector<eld::protocol::PlayerState>& players);
    std::uint32_t elapsedGameplayTick() const;
    void updateFireAnimation();
    void updateRemotePlayers(float dt);
    void endOnlineSession(const std::string& reason);
    void setOnlineTitle(const std::string& status);

    bool online_;
    std::string windowTitle_;
    bool disconnected_ = false;
    std::optional<eld::protocol::WorldJoined> joined_;
    OnlineMovement onlineMovement_;
    std::optional<eld::protocol::PlayerState> pendingCorrection_;
    std::map<std::uint32_t, RemotePlayer> remotePlayers_;
    std::vector<std::size_t> freeRemoteSlots_;
    std::shared_ptr<const eld::render::Model> remoteFallbackModel_;
    float remoteFallbackGroundOffset_ = 0.0f;
    void syncInterfaceSize();
    void invalidateMinimapMap();
    void onEditorModeChanged();
    void processEvents(bool& running);
    void update(float dt);
    eld::render::opengl::OpenGLRenderer::FrameStats render(AuthoringStdio* authoring = nullptr);

    ClientSession&
        server_;


    // Order matters:
    // systems below hold references to objects declared above them.

    eld::host::SdlOpenGLContext
        sdl_;

    eld::asset::Assets
        assets_;

    eld::render::TextureManager
        textureManager_;

    eld::graphics::TextureSystem
        textureSystem_;

    eld::graphics::ModelLibrary
        modelLibrary_;

    WorldScene
        worldScene_;

    eld::world::World world_;

    eld::world::Pathfinder
        pathfinder_;

    eld::runtime::map::WorldStreamer
        worldStreamer_;

    // Render-space origin for the currently displayed world.
    //
    // Runtime Region ownership belongs exclusively to World.
    eld::world::TerrainOrigin
        sceneOrigin_{};

    Player
        player_;

    PlayerController
        playerController_;

    std::optional<std::size_t>
        playerObjectIndex_;

    float playerGroundOffset_ =
        0.0f;


    eld::world::AnimationState playerAnimation_;
    std::shared_ptr<const eld::animation::AnimationData> playerIdleDefinition_;
    std::shared_ptr<const eld::animation::AnimationData> playerWalkDefinition_;
    std::shared_ptr<const eld::animation::AnimationData> playerRunDefinition_;

    std::vector<std::shared_ptr<const eld::render::Model>>
        playerAnimationModels_;

    std::vector<std::shared_ptr<const eld::render::Model>> crystalSwordAttackModels_;

    std::vector<float>
        playerAnimationGroundOffsets_;

    double playerAnimationMillisecondRemainder_ =
        0.0;

    std::vector<std::shared_ptr<const eld::render::Model>>
        playerWalkAnimationModels_;

    std::vector<float>
        playerWalkAnimationGroundOffsets_;

    std::vector<std::shared_ptr<const eld::render::Model>>
        playerRunAnimationModels_;

    std::vector<float>
        playerRunAnimationGroundOffsets_;

    bool playerWalking_ = false;

    std::optional<eld::world::TilePosition>
        selectedTile_;

    std::optional<std::size_t>
        selectedTileObjectIndex_;


    bool selectedTileInteractable_ =
        false;

    enum class PointerAction { Primary, Secondary, Dismiss };
    struct PointerClick {
        InterfacePoint drawable;
        PointerAction action;
    };
    std::vector<PointerClick> pointerClicks_;

    bool clickCrossActive_ = false;
    bool clickCrossRed_ = false;

    InterfacePoint clickCrossPoint_{};

    std::uint64_t clickCrossStartMs_ = 0;

    CameraController
        cameraController_;

    eld::render::RenderScene
        scene_;

    bool wireframe_ = false;
    eld::render::opengl::OpenGLRenderer::WorldPreset worldPreset_ =
        eld::render::opengl::OpenGLRenderer::WorldPreset::Classic;

    eld::render::opengl::OpenGLRenderer::WorldTextureFilter worldTextureFilter_ =
        eld::render::opengl::OpenGLRenderer::WorldTextureFilter::PixelMipmaps;

    bool worldShadows_ = true;

    void showGraphicsPreset() const;
    eld::render::opengl::OpenGLRenderer renderer_;
    CanvasTransform interfaceTransform_;
    CanvasRenderer interfaceRenderer_;
    ClassicInterface interface_;
    eld::graphics::ClassicMinimapMap minimapMap_;
    std::optional<int> minimapPlane_;
    std::shared_ptr<const eld::location::LocationData> fireDefinition_;
    std::vector<eld::graphics::ClassicMinimapSceneryOverride> minimapScenery_;
    GameplayInput gameplay_;
    eld::graphics::WoodcuttingPresentation woodcutting_;
    std::optional<eld::protocol::GameplayTick> confirmedGameplay_;
    std::chrono::steady_clock::time_point gameplayReceived_;
    bool gameplaySceneDirty_ = false;
    struct CombatPose {
        std::uint32_t generation;
        std::uint16_t sequence;
        std::chrono::steady_clock::time_point started;
    };
    struct MeleeFrame {
        std::shared_ptr<const eld::render::Model> model;
        float groundOffset;
    };
    struct MeleeAnimation {
        std::shared_ptr<const eld::animation::AnimationData> definition;
        std::vector<MeleeFrame> frames;
    };
    std::map<std::pair<std::uint32_t, std::uint16_t>, MeleeAnimation> meleeAnimations_;
    std::map<std::uint32_t, CombatPose> combatPoses_;
    std::vector<NpcSwing> npcSwings_;
    bool playerPoseOverride_ = false;
    std::unique_ptr<SceneryEditor> editor_;
    std::optional<eld::world::TilePosition> launchSpawn_;
    eld::world::TilePosition playtestSpawn_;
};

}
