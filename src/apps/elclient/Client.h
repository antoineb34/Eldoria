#pragma once

#include <cstdint>

#include <cstddef>
#include <map>
#include <memory>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "assets/AssetManager.h"
#include "interface/CanvasRenderer.h"
#include "CameraController.h"
#include "Player.h"
#include "PlayerController.h"
#include "OnlineMovement.h"
#include "WorldScene.h"
#include "model/ModelData.h"
#include "world/Region.h"

#include "world/World.h"
#include "world/Pathfinder.h"
#include "map/WorldStreamer.h"
#include "map/PlacementRevisions.h"
#include "host/sdl/SdlOpenGLContext.h"

#include "model/ModelSystem.h"
#include "texture/TextureSystem.h"

#include "render/backend/opengl/OpenGLRenderer.h"
#include "render/animation/AnimationPlayer.h"
#include "render/model/ModelManager.h"
#include "render/scene/RenderScene.h"
#include "render/texture/TextureManager.h"

namespace eld::client {

class ClientSession;
class SceneryEditor;

class Client {
public:
    Client(ClientSession& server, bool online, const std::string& title,
           const std::filesystem::path& cache,
           std::optional<eld::runtime::map::PlacementRevisions> workspace,
           std::optional<eld::world::TilePosition> launchSpawn);
    ~Client();

    int run();

private:
    void buildWorld(std::optional<eld::world::TilePosition> spawn = std::nullopt);

    const eld::world::Region* regionAt(
        int worldX,
        int worldY
    ) const;

    void spawnPlayer(const eld::world::TilePosition& spawn);
    void movePlayer(int dx, int dy);

    void walkPlayerTo(
        const eld::world::TilePosition& destination,
        bool running
    );

    void syncPlayerRenderObject();
    bool placePlayerObject(const Player& player, float groundOffset, eld::render::RenderObject& object);

    void syncCameraToPlayer();

    std::optional<eld::world::TilePosition>
    pickTerrainTile(
        float mouseX,
        float mouseY
    ) const;
    const eld::world::Location*
    findInteractableLocationAt(
        const eld::world::TilePosition& tile
    ) const;


    void selectTerrainTile(
        const eld::world::TilePosition& tile,
        bool interactable
    );

    void drawClickCross();
    void updateMouseSelection();

    void buildPlayerIdleAnimation(
        const eld::model::ModelData& appearance
    );

    void updatePlayerAnimation(float dt);

    void setPlayerWalking(bool walking);
    void updatePlayerMovement(float dt);


    struct WalkIntent {
        eld::world::TilePosition destination;
        bool adjacentOnly = false;
    };

    struct RemotePlayer {
        eld::world::TilePosition from;
        eld::world::TilePosition to;
        FacingDirection facing = FacingDirection::South;
        std::size_t sceneSlot = 0;
        float elapsed = 0.0f;
        bool walking = false;
        eld::render::AnimationPlayer animation;
        double animationRemainder = 0.0;
    };

    void reconcileServerPositions();
    void applySnapshot(const eld::protocol::WorldSnapshot& snapshot);
    void correctLocalPlayer();
    void submitOnlineWalk(WalkIntent intent);
    bool startOnlineStep();
    void updateRemoteRoster(const std::vector<eld::protocol::PlayerState>& players);
    void updateRemotePlayers(float dt);
    void endOnlineSession(const std::string& reason);
    void setOnlineTitle(const std::string& status);

    bool online_;
    std::string windowTitle_;
    bool disconnected_ = false;
    std::optional<eld::protocol::WorldJoined> joined_;
    OnlineMovement onlineMovement_;
    std::optional<WalkIntent> pendingIntent_;
    std::optional<eld::protocol::PlayerState> pendingCorrection_;
    std::map<std::uint32_t, RemotePlayer> remotePlayers_;
    std::vector<std::size_t> freeRemoteSlots_;
    eld::render::ModelHandle remoteFallbackModel_;
    float remoteFallbackGroundOffset_ = 0.0f;
    void syncInterfaceSize();
    void processEvents(bool& running);
    void update(float dt);
    eld::render::opengl::OpenGLRenderer::FrameStats render();

    ClientSession&
        server_;


    // Order matters:
    // systems below hold references to objects declared above them.

    eld::host::SdlOpenGLContext
        sdl_;

    eld::asset::AssetManager
        assets_;

    eld::render::TextureManager
        textureManager_;

    eld::render::ModelManager
        modelManager_;

    eld::render::OwnedModels playerModels_;

    eld::graphics::TextureSystem
        textureSystem_;

    eld::graphics::ModelSystem
        modelSystem_;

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


    eld::render::AnimationPlayer
        playerAnimation_;

    std::vector<eld::render::ModelHandle>
        playerAnimationModels_;

    std::vector<eld::render::ModelHandle> crystalSwordAttackModels_;

    std::vector<float>
        playerAnimationGroundOffsets_;

    double playerAnimationMillisecondRemainder_ =
        0.0;

    std::vector<eld::render::ModelHandle>
        playerWalkAnimationModels_;

    std::vector<float>
        playerWalkAnimationGroundOffsets_;

    std::vector<eld::render::ModelHandle>
        playerRunAnimationModels_;

    std::vector<float>
        playerRunAnimationGroundOffsets_;

    bool playerWalking_ = false;

    bool playerRunning_ =
        false;


    bool playerRunningAnimationActive_ =
        false;

    std::optional<eld::world::TilePosition>
        selectedTile_;

    std::optional<std::size_t>
        selectedTileObjectIndex_;

    std::optional<eld::render::ModelHandle>
        selectedTileModel_;


    bool selectedTileInteractable_ =
        false;

    struct TerrainClick {
        float x;
        float y;
        bool running;
    };
    std::optional<TerrainClick> terrainClick_;

    bool clickCrossActive_ = false;
    bool clickCrossRed_ = false;

    float clickCrossX_ = 0.0f;
    float clickCrossY_ = 0.0f;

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
    std::unique_ptr<SceneryEditor> editor_;
    std::optional<eld::world::TilePosition> launchSpawn_;
    eld::world::TilePosition playtestSpawn_;
    ClassicLayout interfaceLayout_;
    CanvasTransform interfaceTransform_;
    CanvasRenderer interfaceRenderer_;
};

}
