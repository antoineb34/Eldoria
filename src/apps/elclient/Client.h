#pragma once

#include <cstdint>

#include <cstddef>
#include <optional>
#include <vector>

#include "assets/AssetManager.h"
#include "CameraController.h"
#include "Player.h"
#include "PlayerController.h"
#include "WorldScene.h"
#include "model/ModelData.h"
#include "world/Region.h"

#include "world/World.h"
#include "world/Pathfinder.h"
#include "map/WorldStreamer.h"
#include "map/TerrainPicker.h"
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

class Client {
public:
    explicit Client(ClientSession& server);

    int run();

private:
    void buildWorld();

    const eld::world::Region* regionAt(
        int worldX,
        int worldY
    ) const;

    void spawnPlayer();
    void movePlayer(int dx, int dy);

    void walkPlayerTo(
        const eld::world::TilePosition& destination,
        bool running
    );

    void syncPlayerRenderObject();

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


    void reconcileServerPositions();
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

    eld::graphics::TerrainPicker
        terrainPicker_;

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

    bool leftMouseWasDown_ = false;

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
};

}
