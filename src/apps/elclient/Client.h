#pragma once

#include "apps/content/ProjectContent.h"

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
#include "animation/AnimationLibrary.h"
#include "interface/ClassicInterface.h"
#include "CameraController.h"
#include "Player.h"
#include "PlayerController.h"
#include "OnlineMovement.h"
#include "WorldScene.h"
#include "assets/model/Model.h"
#include "world/region/Region.h"

#include "world/World.h"
#include "world/collision/Pathfinder.h"
#include "world/WorldStreamer.h"
#include "host/sdl/SdlOpenGLContext.h"

#include "model/ModelLibrary.h"
#include "PlayerActionPresentation.h"
#include "GameplayInterfaceAdapter.h"
#include "PlaytestControl.h"
#include "texture/TextureLibrary.h"

#include "render/backend/opengl/OpenGLRenderer.h"
#include "graphics/animation/AnimationLibrary.h"
#include "graphics/animation/AnimationPlayer.h"
#include "render/scene/RenderScene.h"

namespace eld::client {

class ClientSession;

struct GameplayInput {
    std::function<std::optional<WorldTarget>(const WorldScene&, const eld::render::RenderScene&,
        const eld::world::TerrainOrigin&, InterfacePoint)> pickWorldTarget;
    std::function<bool(const GameplayIntent&)> submit;
};

class Client {
public:
    Client(eld::host::SdlOpenGLContext& host, ClientSession& server, bool online, const std::string& title, app::content::ProjectContent project, GameplayInput gameplay = {},
           const std::filesystem::path& cache = "cache",
           std::optional<eld::world::TilePosition> launchSpawn = std::nullopt, bool logRegions = true);
    ~Client();

    bool initialize();
    // Embedders need the authoritative tile and connection outcome before
    // accepting player input. A local prediction is not a join confirmation.
    std::optional<world::TilePosition> confirmedTile() const noexcept {
        return onlineMovement_.position();
    }
    const std::string& disconnectReason() const noexcept { return disconnectReason_; }
    void releaseInput() noexcept {
        pointerClicks_.clear();
        pointerPosition_ = {-1.f, -1.f};
        cameraController_.cancelDrag();
    }

    // Embedded playtest control is called on the SDL thread. Queries read
    // only received state and actions use the ordinary client transport.
    std::uint32_t playtestTick() const noexcept {
        return confirmedGameplay_ ? confirmedGameplay_->world.tick : 0;
    }
    nlohmann::json playtestInspect(int radius) const;
    nlohmann::json playtestAct(const nlohmann::json& request);

    void resizeViewport(int width, int height,
                        int drawableWidth, int drawableHeight);
    void setPointerPosition(float x, float y);

    void beginFrame(float frameTime);
    std::optional<eld::render::opengl::OpenGLRenderer::FrameStats>
        advanceFrame(float frameTime, const bool* keys);

    void handleEvent(const SDL_Event& event, bool& running);
    int run();
    // The session adapter delivers complete server-tick views on the SDL thread.
    void applyGameplayUpdate(const ConfirmedGameplayUpdate& update);

private:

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
    std::optional<std::string> submitGameplayIntent(const GameplayIntent& intent);

    void buildPlayerIdleAnimation(
        const eld::assets::model::Model& appearance
    );

    void updatePlayerAnimation(float dt);

    void setPlayerWalking(bool walking);
    void updatePlayerMovement(float dt);


    struct RemotePlayer {
        RemoteMovement movement;
        std::uint32_t generation = 0;
        FacingDirection facing = FacingDirection::South;
        std::size_t sceneSlot = 0;
        bool walking = false;
        eld::graphics::AnimationPlayer animation;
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
    void prepareSkillingPlayerModels(const eld::assets::model::Model& body);
    void syncMeleePlayerModels();
    std::optional<eld::client::PlayerActionFrame> meleeFrame(std::uint32_t playerId, bool walking) const;
    void presentGameplayScene();
    void bindGameplayScene();
    std::optional<WorldTarget> pickGameplayTarget(
        const WorldScene& worldScene, const eld::render::RenderScene& scene, InterfacePoint pixel) const;
    std::optional<eld::client::PlayerActionFrame> workFrame(std::uint32_t playerId) const;
    void correctLocalPlayer();
    bool submitOnlineWalk(OnlineMovement::WalkIntent intent);
    bool dispatchOnlineWalk();
    bool startOnlineStep(bool allowPrediction = true);
    void updateRemoteRoster(const std::vector<eld::protocol::PlayerState>& players);
    std::uint32_t elapsedGameplayTick() const;
    void updateFireAnimation();
    void updateRemotePlayers(float dt);
    void endOnlineSession(const std::string& reason);
    void setOnlineTitle(const std::string& status);

    std::chrono::steady_clock::time_point joinDeadline_{};
    bool online_;
    std::string windowTitle_;
    app::content::ProjectContent project_;
    bool logRegions_;
    bool disconnected_ = false;
    std::string disconnectReason_;
    std::optional<eld::protocol::WorldJoined> joined_;
    OnlineMovement onlineMovement_;
    std::optional<eld::protocol::PlayerState> pendingCorrection_;
    std::map<std::uint32_t, RemotePlayer> remotePlayers_;
    std::vector<std::size_t> freeRemoteSlots_;
    std::shared_ptr<const eld::render::RenderModel> remoteFallbackModel_;
    float remoteFallbackGroundOffset_ = 0.0f;
    void syncInterfaceSize();
    void invalidateMinimapMap();
    void processEvents(bool& running);
    void update(float dt);
    eld::render::opengl::OpenGLRenderer::FrameStats render();

    ClientSession&
        server_;


    // Order matters:
    // systems below hold references to objects declared above them.

    eld::host::SdlOpenGLContext& host_;

    eld::asset::Assets
        assets_;

    eld::graphics::AnimationLibrary animations_;

    eld::graphics::TextureLibrary
        textureLibrary_;

    eld::graphics::ModelLibrary
        modelLibrary_;

    WorldScene
        worldScene_;

    eld::world::World world_;

    eld::world::Pathfinder
        pathfinder_;

    eld::world::WorldStreamer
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


    eld::graphics::AnimationPlayer
        playerAnimation_;

    std::vector<std::shared_ptr<const eld::render::RenderModel>>
        playerAnimationModels_;

    std::vector<float>
        playerAnimationGroundOffsets_;

    double playerAnimationMillisecondRemainder_ =
        0.0;

    std::vector<std::shared_ptr<const eld::render::RenderModel>>
        playerWalkAnimationModels_;

    std::vector<float>
        playerWalkAnimationGroundOffsets_;

    std::vector<std::shared_ptr<const eld::render::RenderModel>>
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
    enum class WorldPreset { Classic, EnhancedClassic };
    enum class WorldTextureFilter { Material, PixelMipmaps };
    WorldPreset worldPreset_ = WorldPreset::Classic;
    WorldTextureFilter worldTextureFilter_ = WorldTextureFilter::PixelMipmaps;

    bool worldShadows_ = true;

    void showGraphicsPreset() const;
    eld::render::opengl::OpenGLRenderer renderer_;
    InterfacePoint pointerPosition_{};
    CanvasTransform interfaceTransform_;
    CanvasRenderer interfaceRenderer_;
    ClassicInterface interface_;
    eld::graphics::Minimap minimapMap_;
    std::optional<int> minimapPlane_;
    std::shared_ptr<const eld::location::LocationDefinition> fireDefinition_;
    std::vector<eld::graphics::MinimapSceneryOverride> minimapScenery_;
    GameplayInput gameplay_;
    eld::client::PlayerActionPresentation actionPresentation_;
    std::optional<eld::protocol::GameplayTick> confirmedGameplay_;
    playtest::EventLog playtestHistory_;
    std::chrono::steady_clock::time_point gameplayReceived_;
    bool gameplaySceneDirty_ = false;
    struct CombatPose {
        std::uint32_t generation;
        std::uint16_t sequence;
        std::chrono::steady_clock::time_point started;
        std::uint32_t weapon = 0;
    };
    struct MeleeFrame {
        std::shared_ptr<const eld::render::RenderModel> model;
        float groundOffset;
        std::uint64_t endMilliseconds;
    };
    std::optional<eld::assets::model::Model> meleeBody_;
    std::map<std::pair<std::uint32_t, std::uint16_t>, std::vector<MeleeFrame>> meleeAnimations_;
    std::map<std::uint32_t, CombatPose> combatPoses_;
    std::vector<NpcSwing> npcSwings_;
    bool playerPoseOverride_ = false;
    std::optional<eld::world::TilePosition> launchSpawn_;
};

}
