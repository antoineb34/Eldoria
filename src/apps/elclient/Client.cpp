#include "Client.h"

#include "map/RegionProvider.h"
#include "../OakwatchWoodcutting.h"
#include "GameplayInterfaceAdapter.h"
#include "SceneryEditor.h"
#include "../OakwatchMelee.h"
#include "../StarterMining.h"
#include "../StarterFiremaking.h"
#include "model/InventoryModel.h"
#include "DebugObjModelLoader.h"
#include "network/ClientSession.h"
#include <exception>
#include <filesystem>
#include <optional>
#include "render/animation/ModelAnimator.h"
#include "PlayerAppearanceBuilder.h"

#include "model/ModelSystem.h"
#include <array>
#include <vector>
#include <iostream>
#include <cstdint>
#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

#include "assets/AssetManager.h"

#include "texture/TextureSystem.h"

#include "host/sdl/SdlOpenGLContext.h"

#include "render/model/ModelManager.h"
#include "render/model/ModelResource.h"
#include "render/scene/RenderScene.h"
#include "render/texture/TextureManager.h"

namespace eld::client {

namespace {

eld::render::ModelResource
buildPlayerMarkerModel()
{
    eld::render::ModelResource model;

    eld::render::RenderMaterial material;
    material.alphaMode =
        eld::render::AlphaMode::Opaque;
    material.doubleSided = true;
    material.unlit = true;

    model.materials.push_back(
        material
    );


    eld::render::RenderMesh mesh;

    constexpr float halfWidth =
        0.22f;

    constexpr float height =
        1.4f;

    const eld::math::Vec4 color{
        1.0f,
        0.15f,
        0.75f,
        1.0f
    };


    const auto makeVertex =
        [&](float x, float y, float z)
    {
        eld::render::RenderVertex vertex;

        vertex.position = {
            x,
            y,
            z
        };

        vertex.normal = {
            0.0f,
            1.0f,
            0.0f
        };

        vertex.color =
            color;

        return vertex;
    };


    mesh.vertices = {
        makeVertex(-halfWidth, 0.0f,   -halfWidth),
        makeVertex( halfWidth, 0.0f,   -halfWidth),
        makeVertex( halfWidth, 0.0f,    halfWidth),
        makeVertex(-halfWidth, 0.0f,    halfWidth),

        makeVertex(-halfWidth, height, -halfWidth),
        makeVertex( halfWidth, height, -halfWidth),
        makeVertex( halfWidth, height,  halfWidth),
        makeVertex(-halfWidth, height,  halfWidth)
    };


    mesh.indices = {
        0, 2, 1,
        0, 3, 2,

        4, 5, 6,
        4, 6, 7,

        3, 6, 2,
        3, 7, 6,

        0, 1, 5,
        0, 5, 4,

        0, 4, 7,
        0, 7, 3,

        1, 2, 6,
        1, 6, 5
    };


    eld::render::RenderMeshSection section;

    section.firstIndex = 0;

    section.indexCount =
        static_cast<std::uint32_t>(
            mesh.indices.size()
        );

    section.materialIndex = 0;

    mesh.sections.push_back(
        section
    );

    model.meshes.push_back(
        std::move(mesh)
    );

    return model;
}


constexpr float PlayerModelScale =
    1.0f / 128.0f;


// === CRYSTAL SWORD ATTACK STATE ===
//
// Temporary client-side test state.
// Sequence 390 = scimitar slash.
std::vector<float>
    crystalSwordAttackGroundOffsets;

bool crystalSwordAttackActive =
    false;


// === SWORD COMPARISON STATE ===
//
// Two complete player appearances:
//
//   crystal = generated mesh rigged from Dragon longsword 564
//   dragon  = untouched cache model 564
//
// Y swaps them. T plays the same animation on whichever
// appearance is currently selected.
std::optional<eld::model::ModelData>
    debugCrystalSwordAppearance;

std::optional<eld::model::ModelData>
    debugDragonSwordAppearance;

bool debugUsingCrystalSword =
    true;



constexpr std::uint16_t InitialRegionId =
    12850;


float playerGroundOffset(
    const eld::model::ModelData& model
)
{
    if (model.vertices.empty()) {
        return 0.0f;
    }


    // ModelBuilder converts source coordinates:
    //
    //     source Y -> render -Y
    //
    // and the player is scaled by 1/128.
    //
    // Find the lowest point of the rendered model before
    // translation, then move the model upward by exactly
    // enough to put that point at terrain height.

    float lowestRenderedY =
        -model.vertices.front().y *
        PlayerModelScale;


    for (
        const auto& vertex :
        model.vertices
    ) {
        const float renderedY =
            -vertex.y *
            PlayerModelScale;

        lowestRenderedY =
            std::min(
                lowestRenderedY,
                renderedY
            );
    }


    return -lowestRenderedY;
}


float playerSupportHeight(
    const eld::world::Terrain& terrain,
    const eld::world::TilePosition& tile,
    const eld::world::TileLocalPosition& local,
    int sourcePlane
)
{
    // Approximate where the player's feet/body footprint
    // touches the terrain.
    //
    // One tile = 1 world unit.
    constexpr float radius =
        0.18f;


    const float worldX =
        static_cast<float>(tile.x) +
        local.x;

    const float worldY =
        static_cast<float>(tile.y) +
        local.y;


    constexpr std::array<
        std::array<float, 2>,
        5
    > offsets{{
        { 0.0f,    0.0f    },

        {-radius, -radius   },
        { radius, -radius   },
        { radius,  radius   },
        {-radius,  radius   }
    }};


    float highest =
        -std::numeric_limits<float>::infinity();

    bool found =
        false;


    for (
        const auto& offset :
        offsets
    ) {
        const float sampleX =
            worldX +
            offset[0];

        const float sampleY =
            worldY +
            offset[1];


        const int tileX =
            static_cast<int>(
                std::floor(sampleX)
            );

        const int tileY =
            static_cast<int>(
                std::floor(sampleY)
            );


        const eld::world::TerrainLayerPosition
            position{
                tileX,
                tileY,
                sourcePlane
            };


        if (
            !terrain.contains(
                position
            )
        ) {
            continue;
        }


        const eld::world::TileLocalPosition
            sampleLocal{
                sampleX -
                    static_cast<float>(
                        tileX
                    ),

                sampleY -
                    static_cast<float>(
                        tileY
                    )
            };


        highest =
            std::max(
                highest,
                terrain.heightAt(
                    position,
                    sampleLocal
                )
            );

        found =
            true;
    }


    if (found) {
        return highest;
    }


    // Fallback; normally unreachable while the player
    // remains inside the loaded terrain.
    const eld::world::TerrainLayerPosition
        center{
            tile.x,
            tile.y,
            sourcePlane
        };

    return terrain.heightAt(
        center,
        local
    );
}



}


Client::Client(ClientSession& server, bool online, const std::string& title, GameplayInput gameplay,
               const std::filesystem::path& cache,
               std::optional<eld::runtime::map::PlacementRevisions> workspace,
               std::optional<eld::world::TilePosition> launchSpawn)
    : online_(online),
      windowTitle_(title),
      server_(server),
      sdl_(
          title.c_str(),
          ClassicLayout::Width,
          ClassicLayout::Height
      ),
      assets_(cache),
      playerModels_(modelManager_),
      textureSystem_(
          assets_.textures,
          textureManager_
      ),
      modelSystem_(
          assets_.models,
          textureSystem_,
          modelManager_
      ),
      worldScene_(
          assets_.floors,
          assets_.locations,
          assets_.models,
          textureSystem_,
          modelSystem_,
          modelManager_
      ),
      worldStreamer_(
          world_,
          assets_.maps,
          assets_.locations,
          workspace && !online ? eld::runtime::map::SpawnSource{[this](std::uint16_t region) -> const auto& {
              return editor_ ? editor_->spawns(region) : assets_.maps.locations(region);
          }} : eld::runtime::map::SpawnSource{},
          workspace && !online ? eld::runtime::map::TerrainSource{[this](std::uint16_t region) -> const auto& {
              return editor_ ? editor_->terrain(region) : assets_.maps.terrain(region);
          }} : eld::runtime::map::TerrainSource{}
      ),
      playerController_(
          player_,
          world_,
          pathfinder_
      ),
      renderer_(
          modelManager_,
          textureManager_,
          eld::render::opengl::OpenGLRenderer::Style::LitWorld
      ),
      interface_(assets_, textureSystem_, textureManager_),
      gameplay_(std::move(gameplay)),
      woodcutting_(modelManager_),
      launchSpawn_(launchSpawn)
{
    if (online_ && !gameplay_.pickWorldTarget) {
        gameplay_.pickWorldTarget = [this](const WorldScene& worldScene,
                                           const eld::render::RenderScene& scene,
                                           const eld::world::TerrainOrigin&, InterfacePoint pixel) {
            return pickGameplayTarget(worldScene, scene, pixel);
        };
    }
    if (online_ && !gameplay_.submit) {
        gameplay_.submit = [this](const GameplayIntent& intent) {
            if (isSkillingIntent(intent) && !skillingEnabled()) {
                return false;
            }
            const auto sequence = server_.sendGameplay(toGameplayRequest(intent));
            if (!sequence) {
                return false;
            }
            if (skillingEnabled()) {
                skillingRequests_.sent(*sequence, intent);
            }
            if (std::holds_alternative<ChopIntent>(intent) || std::holds_alternative<TakeIntent>(intent) ||
                std::holds_alternative<AttackIntent>(intent)) {
                onlineMovement_.discardQueuedWalk();
            }
            return true;
        };
    }
    if (workspace && !online_ && sdl_.valid()) {
        auto terrain = eld::runtime::map::makeTerrainAuthoring(assets_.maps, assets_.locations);
        editor_ = std::make_unique<SceneryEditor>(sdl_.window(), sdl_.context(), std::move(*workspace),
            assets_.maps, assets_.locations, world_, worldScene_, modelManager_, scene_, sceneOrigin_,
            assets_.floors, std::move(terrain));
    }
}

void Client::applyGameplayUpdate(const ConfirmedGameplayUpdate& update)
{
    interface_.apply(update);
}

Client::~Client() = default;


void Client::buildWorld(std::optional<eld::world::TilePosition> spawn)
{
    worldScene_.reset();
    minimapScenery_.clear();
    invalidateMinimapMap();
    interface_.invalidateMinimap();

    scene_.objects.clear();

    // --------------------------------------------------------
    // Runtime world ownership
    // --------------------------------------------------------

    world_ =
        eld::world::World{};


    const auto centerCoord =
        eld::world::World::
            regionCoordFromId(
                InitialRegionId
            );


    const auto initialPlayerTile = spawn.value_or(eld::world::TilePosition{
        centerCoord.x * eld::world::World::RegionSize + 32,
        centerCoord.y * eld::world::World::RegionSize + 32,
        0
    });

    const auto initialStreaming =
        worldStreamer_.update(
            initialPlayerTile
        );


    for (
        const auto& failure :
        initialStreaming.failures
    ) {
        std::cout
            << "world load failed | region="
            << failure.regionId
            << " | "
            << failure.message
            << "\n";
    }


    const auto* centerRegion =
        world_.regionAt(initialPlayerTile);


    if (!centerRegion) {
        throw std::runtime_error(
            "Player spawn region failed to load"
        );
    }


    sceneOrigin_ =
        centerRegion
            ->terrain
            .origin();


    cameraController_.reset(
        scene_.camera
    );


    // --------------------------------------------------------
    // Runtime World -> RenderScene bridge
    // --------------------------------------------------------

    std::vector<TreeSceneBinding> bindings;
    std::vector<GroundItemSceneBinding> piles;
    if (skillingEnabled()) {
        using namespace eld::app::starter;
        const auto* copperRegion = world_.regionAt(CopperAnchor);
        std::optional<eld::world::Region> unloaded;
        if (!copperRegion) {
            const auto id = eld::world::World::regionId(eld::world::World::regionCoordAt(CopperAnchor));
            if (!id) {
                throw std::logic_error("Copper binding has no native region");
            }
            unloaded.emplace(eld::runtime::map::RegionProvider(assets_.maps, assets_.locations).load(*id));
            copperRegion = &*unloaded;
        }
        for (const auto& site : CopperSites) {
            const auto matches = [&site](const auto& location) {
                return location.id == site.readyLocation && location.tile == site.anchor &&
                    (location.shape == 10 || location.shape == 11);
            };
            const auto placement = std::ranges::find_if(copperRegion->locations, matches);
            if (placement == copperRegion->locations.end() ||
                std::ranges::find_if(placement + 1, copperRegion->locations.end(), matches) !=
                    copperRegion->locations.end()) {
                throw std::runtime_error(std::string("Expected one native placement for ") + site.key);
            }
            bindings.push_back({site.key,
                {copperRegion->id, static_cast<std::size_t>(placement - copperRegion->locations.begin())},
                site.anchor, site.readyLocation, site.depletedLocation});
        }
        piles = {
            {static_cast<std::uint32_t>(OrdinaryLogs), 1511},
            {static_cast<std::uint32_t>(Ashes), 592},
            {static_cast<std::uint32_t>(CopperOre), 436},
            {static_cast<std::uint32_t>(Tinderbox), 590},
            {static_cast<std::uint32_t>(BronzePickaxe), 1265},
        };
    }
    if (online_ && (!skillingEnabled() || meleeEnabled())) {
        using namespace eld::app::oakwatch;
        const auto* oakwatch = world_.region(RegionId);
        if (!oakwatch || !assets_.locations.contains(StumpLocation)) {
            throw std::runtime_error("Oakwatch tree and stump bindings are unavailable in this cache");
        }
        bindings.push_back({std::string(TreePlacementKey), {RegionId, treePlacement(*oakwatch)},
                            TreeAnchor, ReadyLocation, StumpLocation});
        if (!skillingEnabled()) {
            piles.push_back({Logs, NativeLogs.nativeItem});
        }
        if (meleeEnabled()) {
            piles.push_back({melee::Bones, melee::NativeBones});
        }
    }
    worldScene_.setTreeBindings(std::move(bindings));
    worldScene_.setGroundItemBindings(piles);
    worldScene_.buildLoadedRegions(world_, sceneOrigin_, scene_, initialPlayerTile.plane);


    std::cout
        << "\n=== WORLD SCENE BUILD ===\n"
        << "world regions        = "
        << world_.loadedRegionCount()
        << "\n"
        << "rendered regions     = "
        << worldScene_.renderedRegionCount()
        << "\n"
        << "=========================\n\n";


    playtestSpawn_ = initialPlayerTile;
    spawnPlayer(initialPlayerTile);
    if (editor_) {
        editor_->setPlaytestTiles(player_.tile, playtestSpawn_);
    }
}

void Client::syncInterfaceSize()
{
    int width = 0;
    int height = 0;
    int drawableWidth = 0;
    int drawableHeight = 0;
    SDL_GetWindowSize(sdl_.window(), &width, &height);
    SDL_GetWindowSizeInPixels(sdl_.window(), &drawableWidth, &drawableHeight);
    interfaceTransform_.resize(width, height, drawableWidth, drawableHeight);
}

void Client::invalidateMinimapMap()
{
    minimapPlane_.reset();
}

void Client::onEditorModeChanged()
{
    pointerClicks_.clear();
    onlineMovement_.discardQueuedWalk();
    interface_.closeMenu();
    clickCrossActive_ = false;
    invalidateMinimapMap();
    if (editor_->active()) {
        playerController_.correctTo(player_.tile);
        syncPlayerRenderObject();
        setPlayerWalking(false);
    }
}

void Client::processEvents(
    bool& running
)
{
    SDL_Event event;


    while (
        SDL_PollEvent(
            &event
        )
    ) {
        if (event.type == SDL_EVENT_WINDOW_RESIZED || event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
            pointerClicks_.clear();
            interface_.invalidateMinimap();
            syncInterfaceSize();
        }
        if (editor_) {
            const bool wasActive = editor_->active();
            if (editor_->input(event, interfaceTransform_, interface_.layout())) {
                if (wasActive != editor_->active()) {
                    onEditorModeChanged();
                }
                continue;
            }
        }
        if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_ESCAPE) {
            pointerClicks_.push_back({{}, PointerAction::Dismiss, false});
            continue;
        }
        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_WHEEL) {
            if (!interfaceTransform_.valid()) {
                continue;
            }
            const auto point = event.type == SDL_EVENT_MOUSE_WHEEL
                ? InterfacePoint{event.wheel.mouse_x, event.wheel.mouse_y}
                : InterfacePoint{event.button.x, event.button.y};
            const auto drawable = interfaceTransform_.windowToDrawable(point);
            if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                (event.button.button == SDL_BUTTON_LEFT || event.button.button == SDL_BUTTON_RIGHT)) {
                const auto action = event.button.button == SDL_BUTTON_LEFT
                    ? PointerAction::Primary : PointerAction::Secondary;
                pointerClicks_.push_back({drawable, action, bool(SDL_GetModState() & SDL_KMOD_CTRL)});
                continue;
            }
            if (interface_.menuVisible() || !interfaceTransform_.viewportPixel(interface_.layout().world, drawable)) {
                continue;
            }
        }

        const auto cameraEvent =
            cameraController_.handleEvent(
                event,
                scene_.camera
            );


        if (
            cameraEvent.lockChanged
        ) {
            if (
                cameraController_.locked()
            ) {
                syncCameraToPlayer();

                std::cout
                    << "camera = locked\n";
            }
            else {
                std::cout
                    << "camera = free\n";
            }
        }


        if (
            event.type ==
            SDL_EVENT_QUIT
        ) {
            running =
                false;
        }


        if (
            event.type ==
                SDL_EVENT_KEY_DOWN &&
            !event.key.repeat &&
            event.key.scancode ==
                SDL_SCANCODE_F
        ) {
            wireframe_ = !wireframe_;
        }


        if (
            event.type ==
                SDL_EVENT_KEY_DOWN &&
            !event.key.repeat
        ) {
            const auto key = event.key.scancode;
            // Online players use the fixed avatar and walking movement.
            if (online_ && (key == SDL_SCANCODE_Y || key == SDL_SCANCODE_T || key == SDL_SCANCODE_R)) {
                continue;
            }
            switch (
                event.key.scancode
            ) {
            case SDL_SCANCODE_F6:
            {
                using Preset = eld::render::opengl::OpenGLRenderer::WorldPreset;
                worldPreset_ = worldPreset_ == Preset::Classic
                    ? Preset::EnhancedClassic : Preset::Classic;
                showGraphicsPreset();
                break;
            }

            case SDL_SCANCODE_F7:
            {
                using Renderer = eld::render::opengl::OpenGLRenderer;
                if (worldPreset_ == Renderer::WorldPreset::EnhancedClassic)
                {
                    using Filter = Renderer::WorldTextureFilter;
                    worldTextureFilter_ = worldTextureFilter_ == Filter::PixelMipmaps
                        ? Filter::Material : Filter::PixelMipmaps;
                    showGraphicsPreset();
                }
                break;
            }

            case SDL_SCANCODE_F8:
                if (worldPreset_ == eld::render::opengl::OpenGLRenderer::WorldPreset::EnhancedClassic)
                {
                    worldShadows_ = !worldShadows_;
                    showGraphicsPreset();
                }
                break;

            case SDL_SCANCODE_I:
                movePlayer(
                    0,
                    1
                );
                break;

            case SDL_SCANCODE_K:
                movePlayer(
                    0,
                    -1
                );
                break;

            case SDL_SCANCODE_J:
                movePlayer(
                    -1,
                    0
                );
                break;

            case SDL_SCANCODE_L:
                movePlayer(
                    1,
                    0
                );
                break;


            // === Y: SWITCH TEST SWORD ===
            case SDL_SCANCODE_Y:
            {
                if (
                    !debugCrystalSwordAppearance.has_value() ||
                    !debugDragonSwordAppearance.has_value()
                ) {
                    std::cout
                        << "Sword comparison unavailable\n";

                    break;
                }


                debugUsingCrystalSword =
                    !debugUsingCrystalSword;


                const auto& selectedAppearance =
                    debugUsingCrystalSword
                        ? *debugCrystalSwordAppearance
                        : *debugDragonSwordAppearance;


                // Rebuild idle/walk/run/attack frames using
                // the newly selected complete appearance.
                buildPlayerIdleAnimation(
                    selectedAppearance
                );


                if (
                    playerObjectIndex_.has_value() &&
                    *playerObjectIndex_ <
                        scene_.objects.size()
                ) {
                    scene_.objects[*playerObjectIndex_].model =
                        playerAnimationModels_.empty()
                            ? modelSystem_.create(selectedAppearance, playerModels_)
                            : playerAnimationModels_.front();


                    if (
                        !playerAnimationGroundOffsets_.empty()
                    ) {
                        playerGroundOffset_ =
                            playerAnimationGroundOffsets_.front();
                    }
                    else {
                        playerGroundOffset_ =
                            playerGroundOffset(
                                selectedAppearance
                            );
                    }


                    syncPlayerRenderObject();
                }


                std::cout
                    << "Sword = "
                    << (
                        debugUsingCrystalSword
                            ? "MOONSTONE"
                            : "NATIVE SCIMITAR"
                    )
                    << '\n';

                break;
            }


            // === T: CRYSTAL SWORD ATTACK ===
            case SDL_SCANCODE_T:
            {
                constexpr std::uint16_t
                    attackSequenceId =
                        390;

                if (
                    crystalSwordAttackModels_.empty() ||
                    crystalSwordAttackGroundOffsets.empty() ||
                    !assets_.sequences.contains(
                        attackSequenceId
                    )
                ) {
                    std::cout
                        << "Crystal attack unavailable\n";

                    break;
                }


                crystalSwordAttackActive =
                    true;

                playerAnimation_.setSequence(
                    assets_.sequences.resource(
                        attackSequenceId
                    )
                );

                // Play exactly once.
                playerAnimation_.setLooping(
                    false
                );

                playerAnimation_.restart();
                playerAnimation_.play();

                playerAnimationMillisecondRemainder_ =
                    0.0;


                if (
                    playerObjectIndex_.has_value() &&
                    *playerObjectIndex_ <
                        scene_.objects.size()
                ) {
                    scene_.objects[
                        *playerObjectIndex_
                    ].model =
                        crystalSwordAttackModels_.front();

                    playerGroundOffset_ =
                        crystalSwordAttackGroundOffsets.front();

                    syncPlayerRenderObject();
                }


                std::cout
                    << "Crystal sword attack! "
                    << "(sequence 390)\n";

                break;
            }


            case SDL_SCANCODE_R:
            {
                const bool enabled =
                    playerController_.toggleRunning();

                std::cout
                    << "run = "
                    << (
                        enabled
                            ? "on"
                            : "off"
                    )
                    << "\n";


                // Refresh immediately when toggled during
                // an active route.
                if (
                    playerController_.moving()
                ) {
                    setPlayerWalking(
                        true
                    );
                }

                break;
            }

            default:
                break;
            }
        }
    }
}

void Client::showGraphicsPreset() const
{
    using Renderer = eld::render::opengl::OpenGLRenderer;
    std::string title = "Eldoria - Classic";
    if (worldPreset_ == Renderer::WorldPreset::EnhancedClassic)
    {
        title = worldTextureFilter_ == Renderer::WorldTextureFilter::PixelMipmaps
            ? "Eldoria - Enhanced Classic | pixel mipmaps"
            : "Eldoria - Enhanced Classic | original filtering";
        title += worldShadows_ ? " | shadows on" : " | shadows off";
    }
    SDL_SetWindowTitle(sdl_.window(), title.c_str());
    std::cout << title << '\n';
}

eld::render::opengl::OpenGLRenderer::FrameStats Client::render()
{
    using Renderer = eld::render::opengl::OpenGLRenderer;
    using PolygonMode = Renderer::PolygonMode;
    const float waterTime = worldPreset_ == Renderer::WorldPreset::EnhancedClassic
        ? static_cast<float>(SDL_GetTicks() % 256000u) / 1000.0f : 0.0f;
    if (!interfaceTransform_.valid() || scene_.camera.viewportWidth == 0 ||
        scene_.camera.viewportHeight == 0) {
        return {};
    }
    interfaceRenderer_.beginWorld(scene_.camera.viewportWidth, scene_.camera.viewportHeight);
    const auto committedObjectCount = scene_.objects.size();
    if (editor_) {
        editor_->update();
        const auto& overlays = editor_->overlays();
        scene_.objects.insert(scene_.objects.end(), overlays.begin(), overlays.end());
    }
    const auto stats = renderer_.render(
        scene_,
        {
            .polygonMode = wireframe_ ? PolygonMode::Wireframe : PolygonMode::Fill,
            .clearColor = {0.1f, 0.2f, 0.3f, 1.0f},
            .worldPreset = worldPreset_,
            .worldTextureFilter = worldTextureFilter_,
            .waterTimeSeconds = waterTime,
            .shadows = worldShadows_
        }
    );

    scene_.objects.resize(committedObjectCount);
    float mouseX = 0.0f;
    float mouseY = 0.0f;
    SDL_GetMouseState(&mouseX, &mouseY);
    const auto pointer = interfaceTransform_.windowToDrawable({mouseX, mouseY});
    std::optional<ClassicMinimapProjection> minimap;
    if ((!editor_ || !editor_->active()) && playerObjectIndex_ && !disconnected_ &&
        !pendingCorrection_ && scene_.objects[*playerObjectIndex_].visible) {
        if (minimapPlane_ != player_.tile.plane) {
            minimapMap_ = eld::graphics::buildClassicMinimapMap(
                world_, player_.tile.plane, assets_.floors, assets_.textures,
                assets_.locations, assets_.sprites, minimapScenery_);
            minimapPlane_ = player_.tile.plane;
            interface_.invalidateMinimap();
        }
        minimap = ClassicMinimapProjection::fromCamera(player_.tile, player_.local, scene_.camera);
    }

    const auto walkingDestination = online_ ? onlineMovement_.walkDestination()
                                            : playerController_.walkDestination();
    interfaceRenderer_.beginFrame(interfaceTransform_);
    interface_.drawFrame(interfaceRenderer_, interfaceTransform_, pointer,
                         minimap ? &minimapMap_ : nullptr, minimap, walkingDestination);
    interfaceRenderer_.drawWorld(interface_.layout().world);
    interface_.drawHitsplats(interfaceRenderer_, interfaceTransform_, [this](DamageTarget target) {
        const auto kind = target.kind == DamageTarget::Kind::Player
            ? protocol::CombatActorKind::Player : protocol::CombatActorKind::Npc;
        return combatActorDrawableAnchor({kind, target.id, target.generation});
    });
    interface_.drawSkillingPreview(interfaceRenderer_, interfaceTransform_, pointer,
        [this](InterfacePoint pixel) { return selectWorld(pixel); });
    drawClickCross();
    interface_.drawMenu(interfaceRenderer_, interfaceTransform_, pointer);
    interfaceRenderer_.endFrame();

    if (editor_) {
        const bool wasActive = editor_->active();
        editor_->draw(interfaceTransform_, interface_.layout());
        if (wasActive != editor_->active()) {
            onEditorModeChanged();
        }
    }

    SDL_GL_SwapWindow(
        sdl_.window()
    );

    return stats;
}



void Client::buildPlayerIdleAnimation(
    const eld::model::ModelData& appearance
)
{
    playerAnimation_.clear();

    eld::render::OwnedModels replacement(modelManager_);
    playerAnimationModels_.clear();
    playerAnimationGroundOffsets_.clear();

    playerWalkAnimationModels_.clear();
    playerWalkAnimationGroundOffsets_.clear();

    playerRunAnimationModels_.clear();

    // === CLEAR CRYSTAL ATTACK ===
    crystalSwordAttackModels_.clear();
    crystalSwordAttackGroundOffsets.clear();
    crystalSwordAttackActive = false;
    playerRunAnimationGroundOffsets_.clear();

    playerAnimationMillisecondRemainder_ =
        0.0;


    const auto buildSequence =
        [&](
            std::uint16_t sequenceId,
            std::vector<
                eld::render::ModelHandle
            >& models,
            std::vector<float>& groundOffsets,
            const char* name
        )
    {
        if (
            !assets_.sequences.contains(
                sequenceId
            )
        ) {
            std::cout
                << name
                << " sequence "
                << sequenceId
                << " missing\n";

            return false;
        }


        const auto sequence =
            assets_.sequences.find(
                sequenceId
            );


        if (
            !sequence.has_value() ||
            sequence->resolvedFrames.empty()
        ) {
            std::cout
                << name
                << " sequence "
                << sequenceId
                << " has no frames\n";

            return false;
        }


        eld::render::ModelAnimator animator;


        models.reserve(
            sequence->resolvedFrames.size()
        );

        groundOffsets.reserve(
            sequence->resolvedFrames.size()
        );


        for (
            const auto& sequenceFrame :
            sequence->resolvedFrames
        ) {
            const auto frame =
                sequenceFrame.primary.resource();


            auto animated =
                animator.apply(
                    appearance,
                    frame.frame,
                    frame.skeleton
                );


            groundOffsets.push_back(
                playerGroundOffset(
                    animated.mesh
                )
            );


            models.push_back(
                modelSystem_.create(
                    animated.mesh, replacement
                )
            );
        }


        std::cout
            << name
            << " sequence      = "
            << sequenceId
            << "\n"
            << name
            << " frames        = "
            << models.size()
            << "\n";


        return true;
    };


    constexpr std::uint16_t idleSequenceId =
        PlayerIdleSequence;

    constexpr std::uint16_t walkSequenceId =
        PlayerWalkSequence;

    constexpr std::uint16_t runSequenceId =
        824;


    const bool idleReady =
        buildSequence(
            idleSequenceId,
            playerAnimationModels_,
            playerAnimationGroundOffsets_,
            "idle"
        );


    buildSequence(
        walkSequenceId,
        playerWalkAnimationModels_,
        playerWalkAnimationGroundOffsets_,
        "walk"
    );


    buildSequence(
        runSequenceId,
        playerRunAnimationModels_,
        playerRunAnimationGroundOffsets_,
        "run"
    );


    // === BUILD CRYSTAL ATTACK ===
    constexpr std::uint16_t
        crystalSwordAttackSequenceId =
            390;

    buildSequence(
        crystalSwordAttackSequenceId,
        crystalSwordAttackModels_,
        crystalSwordAttackGroundOffsets,
        "crystal attack"
    );


    playerModels_ = std::move(replacement);
    playerWalking_ = false;
    playerRunningAnimationActive_ = false;


    if (idleReady) {
        playerAnimation_.setSequence(
            assets_.sequences.resource(
                idleSequenceId
            )
        );

        playerAnimation_.setLooping(
            true
        );

        playerAnimation_.restart();
        playerAnimation_.play();
    }
}



void Client::prepareMeleePlayerModels(const eld::model::ModelData& body)
{
    using namespace eld::app::oakwatch::melee;
    const auto sword = assets_.items.find(NativeBronzeSword);
    const auto armed = sword ? eld::graphics::prepareWornMaleModel(body, *sword, assets_.models) : std::nullopt;
    if (!armed) {
        throw std::runtime_error("Missing native worn Bronze sword for Oakwatch melee");
    }

    const auto prepare = [this](std::uint32_t weapon, std::uint16_t sequenceId,
                                const eld::model::ModelData& appearance) {
        const auto sequence = assets_.sequences.find(sequenceId);
        if (!sequence || sequence->resolvedFrames.empty() ||
            sequence->resolvedFrames.size() != sequence->data.frames.size()) {
            throw std::runtime_error("Missing Oakwatch player sequence " + std::to_string(sequenceId));
        }
        auto& frames = meleeAnimations_[{weapon, sequenceId}];
        frames.reserve(sequence->resolvedFrames.size());
        eld::render::AnimationPlayer timeline;
        timeline.setSequence(*sequence);
        const eld::render::ModelAnimator animator;
        std::uint64_t clock = 0;
        for (const auto& entry : sequence->resolvedFrames) {
            const auto frame = entry.primary.resource();
            const auto animated = animator.apply(appearance, frame.frame, frame.skeleton);
            clock += timeline.currentFrameDurationMilliseconds();
            frames.push_back({modelSystem_.create(animated.mesh, playerModels_),
                              playerGroundOffset(animated.mesh), clock});
            timeline.stepForward();
        }
    };
    prepare(BronzeSword, PlayerIdleSequence, *armed);
    prepare(BronzeSword, PlayerWalkSequence, *armed);
    prepare(BronzeSword, SwordStab, *armed);
    prepare(BronzeSword, PlayerDeath, *armed);
    prepare(0, PlayerDeath, body);
}

void Client::updatePlayerAnimation(
    float dt
)
{
    if (!playerObjectIndex_.has_value()) {
        return;
    }

    if (disconnected_) {
        return;
    }
    if (joined_) {
        if (const auto* self = combatPlayer(joined_->selfId);
            self && self->phase == protocol::LifePhase::WaitingRespawn) {
            scene_.objects[*playerObjectIndex_].visible = false;
            return;
        }
        const auto working = !playerController_.moving() && onlineMovement_.position() == player_.tile
            ? workFrame(joined_->selfId) : std::nullopt;
        const auto frame = working ? working : meleeFrame(joined_->selfId, playerController_.moving());
        if (frame) {
            auto& object = scene_.objects[*playerObjectIndex_];
            Player pose = player_;
            pose.facing = frame->facing;
            object.model = frame->model;
            object.visible = placePlayerObject(pose, frame->groundOffset, object);
            playerPoseOverride_ = true;
            return;
        }
    }

    if (std::exchange(playerPoseOverride_, false)) {
        auto& object = scene_.objects[*playerObjectIndex_];
        object.model = remoteFallbackModel_;
        playerGroundOffset_ = remoteFallbackGroundOffset_;
        const bool walking = playerController_.moving();
        playerWalking_ = !walking;
        setPlayerWalking(walking);
    }


    const auto& models =
        crystalSwordAttackActive
            ? crystalSwordAttackModels_
            : !playerWalking_
                ? playerAnimationModels_
                : playerRunning_
                    ? playerRunAnimationModels_
                    : playerWalkAnimationModels_;


    const auto& groundOffsets =
        crystalSwordAttackActive
            ? crystalSwordAttackGroundOffsets
            : !playerWalking_
                ? playerAnimationGroundOffsets_
                : playerRunning_
                    ? playerRunAnimationGroundOffsets_
                    : playerWalkAnimationGroundOffsets_;


    if (models.empty()) {
        return;
    }


    // If sequence 824 is unavailable, running falls back
    // to the walk animation at double playback speed.
    const double animationSpeed =
        !crystalSwordAttackActive &&
        playerWalking_ &&
        playerController_.running() &&
        !playerRunningAnimationActive_
            ? 2.0
            : 1.0;


    playerAnimationMillisecondRemainder_ +=
        static_cast<double>(dt) *
        1000.0 *
        animationSpeed;


    const auto milliseconds =
        static_cast<std::uint64_t>(
            playerAnimationMillisecondRemainder_
        );


    if (milliseconds == 0) {
        return;
    }


    playerAnimationMillisecondRemainder_ -=
        static_cast<double>(
            milliseconds
        );


    const bool frameChanged =
        playerAnimation_.update(
            milliseconds
        );


    // === FINISH CRYSTAL ATTACK ===
    if (
        crystalSwordAttackActive &&
        !playerAnimation_.isPlaying()
    ) {
        crystalSwordAttackActive =
            false;

        const bool walking =
            playerController_.moving();

        const bool running =
            walking &&
            playerController_.running();

        // Force setPlayerWalking() to refresh the sequence
        // even when we were idle before attacking.
        playerWalking_ =
            !walking;

        playerRunning_ =
            !running;

        setPlayerWalking(
            walking
        );

        return;
    }


    if (!frameChanged) {
        return;
    }


    const std::size_t frameIndex =
        playerAnimation_.frameIndex();


    if (
        frameIndex >= models.size() ||
        frameIndex >= groundOffsets.size()
    ) {
        return;
    }


    if (
        *playerObjectIndex_ >=
        scene_.objects.size()
    ) {
        return;
    }


    scene_.objects[
        *playerObjectIndex_
    ].model =
        models[
            frameIndex
        ];


    playerGroundOffset_ =
        groundOffsets[
            frameIndex
        ];


    syncPlayerRenderObject();
}


void Client::setPlayerWalking(
    bool walking
)
{
    const bool running =
        walking &&
        playerController_.running();


    if (
        walking == playerWalking_ &&
        running == playerRunning_
    ) {
        return;
    }


    constexpr std::uint16_t idleSequenceId =
        PlayerIdleSequence;

    constexpr std::uint16_t walkSequenceId =
        PlayerWalkSequence;

    constexpr std::uint16_t runSequenceId =
        824;


    const std::uint16_t sequenceId =
        !walking
            ? idleSequenceId
            : running
                ? runSequenceId
                : walkSequenceId;


    const auto& models =
        !walking
            ? playerAnimationModels_
            : running
                ? playerRunAnimationModels_
                : playerWalkAnimationModels_;


    const auto& groundOffsets =
        !walking
            ? playerAnimationGroundOffsets_
            : running
                ? playerRunAnimationGroundOffsets_
                : playerWalkAnimationGroundOffsets_;


    if (
        models.empty() ||
        groundOffsets.empty() ||
        !assets_.sequences.contains(
            sequenceId
        )
    ) {
        return;
    }


    playerWalking_ =
        walking;

    playerRunning_ =
        running;


    playerAnimation_.setSequence(
        assets_.sequences.resource(
            sequenceId
        )
    );

    playerAnimation_.setLooping(
        true
    );

    playerAnimation_.restart();
    playerAnimation_.play();

    playerAnimationMillisecondRemainder_ =
        0.0;


    if (
        playerObjectIndex_.has_value() &&
        *playerObjectIndex_ <
            scene_.objects.size()
    ) {
        scene_.objects[
            *playerObjectIndex_
        ].model =
            models.front();


        playerGroundOffset_ =
            groundOffsets.front();


        syncPlayerRenderObject();
    }
}


void Client::updatePlayerMovement(
    float dt
)
{
    if (online_ && (disconnected_ || pendingCorrection_)) {
        return;
    }
    const float walkDuration = joined_ ? joined_->tickMilliseconds / 1000.0f : 0.60f;
    for (;;) {
        const auto movement = playerController_.update(dt, walkDuration);
        if (!movement.positionChanged) {
            return;
        }
        syncPlayerRenderObject();
        if (!movement.stepCompleted) {
            return;
        }

        std::cout << "player tile = " << player_.tile.x << ", " << player_.tile.y
                  << ", plane " << player_.tile.plane << '\n';

        if (!online_) {
            if (playerController_.continuePath()) {
                syncPlayerRenderObject();
            } else {
                setPlayerWalking(false);
            }
            return;
        }

        if (!startOnlineStep(false) || movement.remainingTime <= 0.0f) {
            return;
        }
        dt = movement.remainingTime;
    }
}

std::optional<eld::world::TilePosition> Client::pickTerrainTile(
    float mouseX,
    float mouseY
) const {
    return worldScene_.pickTerrainTile(scene_, sceneOrigin_, mouseX, mouseY);
}

void Client::selectTerrainTile(
    const eld::world::TilePosition& tile,
    bool interactable
)
{
    auto* owner =
        world_.regionAt(
            tile
        );

    if (!owner) {
        return;
    }


    auto& terrain =
        owner->terrain;


    const eld::world::TerrainLayerPosition
        position{
            tile.x,
            tile.y,
            0
        };


    if (!terrain.contains(position)) {
        return;
    }


    const auto heights =
        terrain.cornerHeights(
            position
        );


    constexpr float highlightLift =
        0.08f;


    eld::render::ModelResource resource;


    eld::render::RenderMaterial material;

    // Debug selection color: deliberately obnoxious so
    // there is zero ambiguity about which tile was picked.
    if (interactable) {
        material.baseColor = {
            1.0f,
            0.0f,
            0.0f,
            1.0f
        };
    }
    else {
        material.baseColor = {
            1.0f,
            1.0f,
            0.0f,
            1.0f
        };
    }

    material.alphaMode =
        eld::render::AlphaMode::Opaque;

    material.doubleSided =
        true;

    material.unlit =
        true;


    resource.materials.push_back(
        material
    );


    eld::render::RenderMesh mesh;


    const auto addVertex =
        [&](
            float x,
            float y,
            float z
        )
        {
            eld::render::RenderVertex vertex{};

            vertex.position = {
                x,
                y + highlightLift,
                z
            };

            vertex.normal = {
                0.0f,
                1.0f,
                0.0f
            };

            if (interactable) {
                vertex.color = {
                    1.0f,
                    0.0f,
                    0.0f,
                    1.0f
                };
            }
            else {
                vertex.color = {
                    1.0f,
                    1.0f,
                    0.0f,
                    1.0f
                };
            }

            mesh.vertices.push_back(
                vertex
            );
        };


    addVertex(
        0.0f,
        heights.southwest,
        0.0f
    );

    addVertex(
        1.0f,
        heights.southeast,
        0.0f
    );

    addVertex(
        1.0f,
        heights.northeast,
        -1.0f
    );

    addVertex(
        0.0f,
        heights.northwest,
        -1.0f
    );


    mesh.indices = {
        0, 1, 2,
        0, 2, 3
    };


    eld::render::RenderMeshSection section;

    section.firstIndex = 0;
    section.indexCount = 6;
    section.materialIndex = 0;
    section.depthBias = -0.02f;


    mesh.sections.push_back(
        section
    );


    resource.meshes.push_back(
        mesh
    );


    if (
        selectedTileModel_.has_value() &&
        modelManager_.isValid(
            *selectedTileModel_
        )
    ) {
        modelManager_.destroy(
            *selectedTileModel_
        );
    }


    selectedTileModel_ =
        modelManager_.create(
            resource
        );


    eld::render::RenderObject object;

    object.model =
        *selectedTileModel_;


    const auto& origin =
        sceneOrigin_;


    object.transform.position = {
        static_cast<float>(
            tile.x -
            origin.x
        ),

        0.0f,

        -static_cast<float>(
            tile.y -
            origin.y
        )
    };


    if (
        selectedTileObjectIndex_.has_value() &&
        *selectedTileObjectIndex_ <
            scene_.objects.size()
    ) {
        scene_.objects[
            *selectedTileObjectIndex_
        ] = object;
    }
    else {
        selectedTileObjectIndex_ =
            scene_.objects.size();

        scene_.objects.push_back(
            object
        );
    }


    selectedTile_ =
        tile;
}


void Client::drawClickCross()
{
    if (!clickCrossActive_) {
        return;
    }
    const auto elapsed = SDL_GetTicks() - clickCrossStartMs_;
    if (elapsed >= 400) {
        clickCrossActive_ = false;
        return;
    }
    const auto frame = static_cast<std::uint16_t>((clickCrossRed_ ? 4 : 0) + elapsed / 100);
    interface_.drawCross(interfaceRenderer_, static_cast<int>(clickCrossPoint_.x),
                         static_cast<int>(clickCrossPoint_.y), frame);
}

WorldSelection Client::selectWorld(InterfacePoint pixel)
{
    WorldSelection selection;
    if (playerObjectIndex_ && !disconnected_) {
        selection.ground = pickTerrainTile(pixel.x, pixel.y);
        if (gameplay_.pickWorldTarget) {
            selection.target = gameplay_.pickWorldTarget(worldScene_, scene_, sceneOrigin_, pixel);
        }
        if (!selection.target && selection.ground && skillingEnabled() &&
            confirmedGameplay_ && confirmedGameplay_->skilling) {
            const auto& tile = *selection.ground;
            const auto& rocks = confirmedGameplay_->skilling->rocks;
            const auto found = std::ranges::find_if(rocks, [&tile](const auto& rock) {
                return rock.anchor.x == tile.x && rock.anchor.y == tile.y && rock.anchor.plane == tile.plane;
            });
            if (found != rocks.end()) {
                if (const auto rock = copperRockTarget(*found)) {
                    selection.target = *rock;
                }
            }
        }
    }
    return selection;
}

void Client::updateMouseSelection()
{
    const auto select = [this](InterfacePoint pixel) { return selectWorld(pixel); };

    for (const auto& click : pointerClicks_) {
        if (click.action == PointerAction::Dismiss) {
            interface_.closeMenu();
            continue;
        }
        dispatch(interface_.click(interfaceTransform_, click.drawable, click.action == PointerAction::Primary,
                                  click.running, select), click.drawable);
    }
    pointerClicks_.clear();
}

void Client::dispatch(InterfaceAction action, InterfacePoint point)
{
    const auto showCross = [this, point](bool interactable) {
        clickCrossActive_ = true;
        clickCrossRed_ = interactable;
        clickCrossPoint_ = interfaceTransform_.drawableToCanvas(point);
        clickCrossStartMs_ = SDL_GetTicks();
    };
    if (const auto* walk = std::get_if<WalkSelection>(&action)) {
        if (walk->source == WalkSource::Minimap) {
            if (disconnected_ || pendingCorrection_ || !playerObjectIndex_ ||
                walk->destination.plane != player_.tile.plane || !world_.regionAt(walk->destination)) {
                return;
            }
        } else {
            showCross(false);
        }
        walkPlayerTo(walk->destination, walk->running);
    } else if (auto* examine = std::get_if<ExamineSelection>(&action)) {
        interface_.message(std::move(examine->description));
    } else if (const auto* intent = std::get_if<GameplayIntent>(&action)) {
        if (const auto* attack = std::get_if<AttackIntent>(intent); attack && online_ && !currentNpc(attack->npc)) {
            interface_.message("That target is no longer available.");
            return;
        }
        const auto* mine = std::get_if<MineIntent>(intent);
        if (mine && !interface_.canSubmit(*mine)) {
            interface_.message("That target is no longer available.");
            return;
        }
        if (const auto* light = std::get_if<LightLogIntent>(intent); light && !interface_.canSubmit(*light)) {
            interface_.message("Your inventory has changed.");
            return;
        }
        if (gameplay_.submit && !disconnected_ && gameplay_.submit(*intent)) {
            if (isSkillingIntent(*intent)) {
                onlineMovement_.discardQueuedWalk();
            }
            if (std::holds_alternative<ChopIntent>(*intent) || std::holds_alternative<TakeIntent>(*intent) ||
                std::holds_alternative<AttackIntent>(*intent) || mine) {
                showCross(true);
            }
        } else {
            interface_.message("That action is unavailable in this session.");
        }
    }
}

void Client::syncCameraToPlayer()
{
    if (
        !playerObjectIndex_.has_value()
    ) {
        return;
    }


    if (
        *playerObjectIndex_ >=
        scene_.objects.size()
    ) {
        return;
    }


    cameraController_.follow(
        scene_.camera,
        scene_.objects[
            *playerObjectIndex_
        ].transform.position
    );
}

void Client::syncPlayerRenderObject()
{
    if (
        !playerObjectIndex_.has_value()
    ) {
        return;
    }


    if (
        *playerObjectIndex_ >=
        scene_.objects.size()
    ) {
        return;
    }


    auto& object = scene_.objects[*playerObjectIndex_];
    object.visible = placePlayerObject(player_, playerGroundOffset_, object);
}

bool Client::placePlayerObject(
    const Player& player, float groundOffset, eld::render::RenderObject& object
)
{
    const auto* playerRegion =
        regionAt(
            player.tile.x,
            player.tile.y
        );


    if (!playerRegion) {
        return false;
    }


    const auto& terrain =
        playerRegion->terrain;


    constexpr int sourcePlane =
        0;


    const eld::world::TerrainLayerPosition
        terrainPosition{
            player.tile.x,
            player.tile.y,
            sourcePlane
        };


    if (
        !terrain.contains(
            terrainPosition
        )
    ) {
        return false;
    }


    const float groundHeight =
        playerSupportHeight(
            terrain,
            player.tile,
            player.local,
            sourcePlane
        );


    const auto& sceneOrigin = sceneOrigin_;

    constexpr float eighthTurn =
        0.78539816339f;

    constexpr float quarterTurn =
        1.57079632679f;

    constexpr float halfTurn =
        3.14159265359f;


    switch (player.facing) {
    case FacingDirection::North:
        object.transform.rotation.y =
            halfTurn;
        break;

    case FacingDirection::NorthEast:
        object.transform.rotation.y =
            halfTurn -
            eighthTurn;
        break;

    case FacingDirection::East:
        object.transform.rotation.y =
            quarterTurn;
        break;

    case FacingDirection::SouthEast:
        object.transform.rotation.y =
            eighthTurn;
        break;

    case FacingDirection::South:
        object.transform.rotation.y =
            0.0f;
        break;

    case FacingDirection::SouthWest:
        object.transform.rotation.y =
            -eighthTurn;
        break;

    case FacingDirection::West:
        object.transform.rotation.y =
            halfTurn +
            quarterTurn;
        break;

    case FacingDirection::NorthWest:
        object.transform.rotation.y =
            halfTurn +
            eighthTurn;
        break;
    }


    object.transform.position = {
        static_cast<float>(
            player.tile.x -
            sceneOrigin.x
        ) +
            player.local.x,

        groundHeight +
            groundOffset,

        -(
            static_cast<float>(
                player.tile.y -
                sceneOrigin.y
            ) +
            player.local.y
        )
    };
    return true;
}


void Client::walkPlayerTo(
    const eld::world::TilePosition& destination,
    bool running
)
{

    if (online_) {
        submitOnlineWalk({destination});
        return;
    }

    playerController_.setRunning(
        running
    );

    const auto walk =
        playerController_.walkTo(
            destination
        );


    const auto& source =
        walk.source;

    const auto& result =
        walk.path;


    switch (result.status) {
    case eld::world::PathStatus::Success:
        std::cout
            << "movement | dispatch WalkRequest"
            << " | source="
            << source.x
            << ","
            << source.y
            << ","
            << source.plane
            << " | destination="
            << destination.x
            << ","
            << destination.y
            << ","
            << destination.plane
            << " | steps="
            << result.tiles.size()
            << "\n";


        break;


    case eld::world::PathStatus::RegionMissing:
        std::cout
            << "path region missing | "
            << source.x
            << ","
            << source.y
            << " -> "
            << destination.x
            << ","
            << destination.y
            << "\n";

        return;


    case eld::world::PathStatus::
        CrossRegionUnsupported:
        std::cout
            << "path crosses region seam | "
            << source.x
            << ","
            << source.y
            << " -> "
            << destination.x
            << ","
            << destination.y
            << "\n";

        return;


    case eld::world::PathStatus::NotFound:
        std::cout
            << "path not found | "
            << source.x
            << ","
            << source.y
            << " -> "
            << destination.x
            << ","
            << destination.y
            << "\n";

        return;


    case eld::world::PathStatus::
        BrokenParentChain:
        std::cout
            << "broken path parent chain\n";

        return;


    case eld::world::PathStatus::SameTile:
    case eld::world::PathStatus::PlaneMismatch:
    case eld::world::PathStatus::InvalidRegion:
        return;
    }


    std::cout
        << "path | "
        << source.x
        << ","
        << source.y
        << " -> "
        << destination.x
        << ","
        << destination.y
        << " steps="
        << result.steps
        << " turns="
        << result.turns
        << "\n";


    if (playerController_.moving()) {
        setPlayerWalking(
            true
        );

        syncPlayerRenderObject();
    }
}

void Client::movePlayer(
    int dx,
    int dy
)
{

    if (online_) {
        if (const auto& source = onlineMovement_.position()) {
            submitOnlineWalk({{source->x + dx, source->y + dy, source->plane}, true});
        }
        return;
    }

    playerController_.setRunning(
        false
    );

    if (
        !playerController_.moveBy(
            dx,
            dy
        )
    ) {
        return;
    }


    setPlayerWalking(
        true
    );

    syncPlayerRenderObject();
}

const eld::world::Region*
Client::regionAt(
    int worldX,
    int worldY
) const
{
    return
        world_.regionAt({
            worldX,
            worldY,
            0
        });
}



void Client::spawnPlayer(const eld::world::TilePosition& spawn)
{
    const auto& terrain = world_.regionAt(spawn)->terrain;
    const auto localX = static_cast<std::size_t>(spawn.x - terrain.origin().x);
    const auto localY = static_cast<std::size_t>(spawn.y - terrain.origin().y);
    constexpr int sourcePlane = 0;
    const auto terrainPosition = terrain.layerPosition(sourcePlane, localX, localY);
    player_.tile = spawn;
    if (!online_) {
        player_.tile.plane = terrain.tile(terrainPosition).scenePlane;
    }
    player_.local = {0.5f, 0.5f};

    const float groundHeight =
        playerSupportHeight(
            terrain,
            player_.tile,
            player_.local,
            sourcePlane
        );


    const auto& origin =
        sceneOrigin_;


    PlayerAppearanceBuilder
        appearanceBuilder;

    auto appearance =
        appearanceBuilder.buildDefaultMale(
            assets_.identityKits,
            assets_.models
        );


    eld::render::ModelHandle
        playerModel;


    bool usingDebugMarker =
        false;


    if (appearance.has_value() && !online_) {

        // === SWORD COMPARISON SETUP ===
        //
        // Moonstone Scimitar experiment:
        //
        //   generated asset
        //       vs
        //   native worn scimitar model 490

        try {
            constexpr std::uint16_t
                referenceSwordModelId =
                    490;

            const auto* referenceSword =
                assets_.models.find(
                    referenceSwordModelId
                );

            if (referenceSword == nullptr) {
                std::cerr
                    << "Scimitar comparison: model 490 "
                    << "is missing\n";
            }
            else {
                const eld::model::ModelData
                    baseAppearance =
                        *appearance;


                // --------------------------------------------
                // Native RuneScape scimitar
                // --------------------------------------------

                debugDragonSwordAppearance =
                    baseAppearance;

                eld::elclient::debug::appendModel(
                    *debugDragonSwordAppearance,
                    *referenceSword
                );


                // --------------------------------------------
                // Generated Moonstone Scimitar
                // --------------------------------------------

                auto moonstoneScimitar =
                    eld::elclient::debug::loadObj(
                        "dataset/ml/"
                        "generated_awakened_moonstone_scimitar/"
                        "awakened_moonstone_scimitar.obj"
                    );


                // ============================================
                // AWAKENED MOONSTONE FINAL WORN PLACEMENT
                //
                // Proven V3 placement grammar:
                //
                //   fit -> mirror Y profile
                //       -> exact semantic grip
                //       -> translate to native hand
                //
                // grip indices are generated from meta.json.
                // ============================================

                eld::elclient::debug::
                    fitToWornReference(
                        moonstoneScimitar,
                        *referenceSword
                    );


                if (!moonstoneScimitar.vertices.empty()) {

                    float minY =
                        moonstoneScimitar.vertices.front().y;

                    float maxY =
                        minY;


                    for (
                        const auto& vertex :
                        moonstoneScimitar.vertices
                    ) {
                        minY =
                            std::min(
                                minY,
                                vertex.y
                            );

                        maxY =
                            std::max(
                                maxY,
                                vertex.y
                            );
                    }


                    const float centerY =
                        (minY + maxY)
                        * 0.5f;


                    for (
                        auto& vertex :
                        moonstoneScimitar.vertices
                    ) {
                        vertex.y =
                            centerY
                            - (
                                vertex.y
                                - centerY
                            );
                    }


                    constexpr std::size_t gripBegin =
                        114;

                    constexpr std::size_t gripEnd =
                        146;


                    if (
                        moonstoneScimitar.vertices.size()
                        >= gripEnd
                    ) {
                        float gripX = 0.0f;
                        float gripY = 0.0f;
                        float gripZ = 0.0f;


                        for (
                            std::size_t index =
                                gripBegin;
                            index < gripEnd;
                            ++index
                        ) {
                            const auto& vertex =
                                moonstoneScimitar.vertices[
                                    index
                                ];

                            gripX += vertex.x;
                            gripY += vertex.y;
                            gripZ += vertex.z;
                        }


                        constexpr float gripCount =
                            static_cast<float>(
                                gripEnd
                                - gripBegin
                            );


                        gripX /= gripCount;
                        gripY /= gripCount;
                        gripZ /= gripCount;


                        constexpr float nativeGripX =
                            -29.0f;

                        constexpr float nativeGripY =
                            -98.25f;

                        constexpr float nativeGripZ =
                            2.50f;


                        const float dx =
                            nativeGripX
                            - gripX;

                        const float dy =
                            nativeGripY
                            - gripY;

                        const float dz =
                            nativeGripZ
                            - gripZ;


                        for (
                            auto& vertex :
                            moonstoneScimitar.vertices
                        ) {
                            vertex.x += dx;
                            vertex.y += dy;
                            vertex.z += dz;
                        }


                        std::cout
                            << "Awakened Moonstone profile Y = "
                            << centerY
                            << '\n'

                            << "Awakened exact grip = "
                            << gripX << ", "
                            << gripY << ", "
                            << gripZ << '\n'

                            << "Awakened grip correction = "
                            << dx << ", "
                            << dy << ", "
                            << dz << '\n'

                            << "Awakened final grip = "
                            << nativeGripX << ", "
                            << nativeGripY << ", "
                            << nativeGripZ << '\n';
                    }
                }


                const auto generatedVertices =
                    moonstoneScimitar.vertices.size();

                const auto generatedFaces =
                    moonstoneScimitar.faces.size();


                debugCrystalSwordAppearance =
                    baseAppearance;

                eld::elclient::debug::appendModel(
                    *debugCrystalSwordAppearance,
                    moonstoneScimitar
                );


                // Start on our generated asset.
                debugUsingCrystalSword =
                    true;

                *appearance =
                    *debugCrystalSwordAppearance;


                std::cout
                    << "Moonstone Scimitar comparison ready\n"
                    << "  Y = switch generated/native\n"
                    << "  T = attack\n"
                    << "  moonstone = "
                    << generatedVertices
                    << " vertices, "
                    << generatedFaces
                    << " faces\n"
                    << "  native scimitar 490 = "
                    << referenceSword->vertices.size()
                    << " vertices, "
                    << referenceSword->faces.size()
                    << " faces\n";
            }
        }
        catch (
            const std::exception& error
        ) {
            std::cerr
                << "Moonstone Scimitar setup failed: "
                << error.what()
                << '\n';
        }

    }

    if (appearance.has_value()) {
        playerGroundOffset_ =
            playerGroundOffset(
                *appearance
            );

        buildPlayerIdleAnimation(
            *appearance
        );
        if (online_) {
            const auto* dataDirectory = SDL_GetBasePath();
            if (!dataDirectory) {
                throw std::runtime_error("Could not locate ElClient data: " + std::string{SDL_GetError()});
            }
            const auto bindings = std::filesystem::path{dataDirectory} / "animation_bindings.csv";
            const eld::animation::presentation::AnimationPresentationCatalog catalog(bindings);
            woodcutting_.clear();
            for (const auto& axe : eld::app::oakwatch::NativeAxes) {
                if (!woodcutting_.prepare(axe.item, axe.nativeItem, *appearance, catalog, assets_.items,
                                         assets_.models, assets_.sequences, modelSystem_)) {
                    throw std::runtime_error("Missing Oakwatch axe presentation for item "
                                             + std::to_string(axe.nativeItem));
                }
            }
        }

        if (skillingEnabled()) {
            prepareSkillingPlayerModels(*appearance);
        }
        if (meleeEnabled()) {
            prepareMeleePlayerModels(*appearance);
        }

        if (!playerAnimationModels_.empty()) {
            playerModel =
                playerAnimationModels_.front();

            playerGroundOffset_ =
                playerAnimationGroundOffsets_.front();
        }
        else {
            playerModel =
                modelSystem_.create(*appearance, playerModels_);
        }
    } else {
        usingDebugMarker =
            true;

        playerGroundOffset_ =
            0.0f;

        playerModel =
            playerModels_.create(
                buildPlayerMarkerModel()
            );
    }


    eld::render::RenderObject object;

    object.model =
        playerModel;

    if (!usingDebugMarker) {
        object.transform.scale = {
            PlayerModelScale,
            PlayerModelScale,
            -PlayerModelScale
        };
    }

    object.transform.position = {
        static_cast<float>(
            player_.tile.x -
            origin.x
        ) + player_.local.x,

        groundHeight +
            playerGroundOffset_,

        -(
            static_cast<float>(
                player_.tile.y -
                origin.y
            ) + player_.local.y
        )
    };

    object.visible =
        true;


    playerObjectIndex_ =
        scene_.objects.size();

    scene_.objects.push_back(
        object
    );

    syncPlayerRenderObject();


    std::cout
        << "=== PLAYER ===\n"
        << "tile              = "
        << player_.tile.x
        << ", "
        << player_.tile.y
        << ", plane "
        << player_.tile.plane
        << "\n"
        << "region local      = "
        << localX
        << ", "
        << localY
        << "\n"
        << "ground height     = "
        << groundHeight
        << "\n"
        << "ground offset     = "
        << playerGroundOffset_
        << "\n"
        << "appearance        = "
        << (
            usingDebugMarker
                ? "debug marker"
                : "default male identity kits"
        )
        << "\n\n";
}


int Client::run()
{

    if (!sdl_.valid()) {
        return 1;
    }

    if (online_) {
        setOnlineTitle("Joining");
    } else {
        buildWorld(launchSpawn_);
    }

    bool running = true;

    using Clock =
        std::chrono::steady_clock;

    auto previousFrame =
        Clock::now();

    const auto joinDeadline = previousFrame + std::chrono::seconds(6);
    auto fpsStart =
        previousFrame;

    int fpsFrameCount = 0;

    while (running) {
        const auto now = Clock::now();
        const float frameTime = std::chrono::duration<float>(now - previousFrame).count();
        previousFrame = now;

        if (online_ && !disconnected_) {
            // Only already-available steps may consume the elapsed frame time.
            // A batch received after a stall begins playback from the current pose.
            updatePlayerMovement(frameTime);
            if (joined_) {
                const float interval = joined_->tickMilliseconds / 1000.0f;
                for (auto& [id, remote] : remotePlayers_) {
                    remote.movement.advance(frameTime, interval);
                }
            }
            reconcileServerPositions();
            if (!playerObjectIndex_ && Clock::now() >= joinDeadline) {
                endOnlineSession("initial world synchronization timed out");
            }
        }
        syncInterfaceSize();
        processEvents(running);
        if (!running) {
            break;
        }

        const float dt = std::min(frameTime, 0.1f);

        const auto viewport = interfaceTransform_.drawable(interface_.layout().world);
        if (!interfaceTransform_.valid() || viewport.width <= 0 || viewport.height <= 0) {
            pointerClicks_.clear();
            SDL_Delay(16);
            continue;
        }
        cameraController_.setViewport(scene_.camera, viewport.width, viewport.height);

        const bool* keys =
            SDL_GetKeyboardState(
                nullptr
            );


        const bool neutralKeys[SDL_SCANCODE_COUNT]{};
        cameraController_.update(
            scene_.camera,
            dt,
            editor_ && editor_->capturesKeyboard() ? neutralKeys : keys
        );


        if (!playerObjectIndex_) {
            updateMouseSelection();
            render();
            SDL_Delay(16);
            continue;
        }

        if (!online_ && (!editor_ || !editor_->active())) {
            updatePlayerMovement(dt);
        }
        if (editor_) {
            editor_->setPlaytestTiles(player_.tile, playtestSpawn_);
        }

        const auto& streamTile = pendingCorrection_ ? *onlineMovement_.position() : player_.tile;
        const auto streaming = worldStreamer_.update(streamTile);
        if (!streaming.loaded.empty() || !streaming.unloaded.empty()) {
            invalidateMinimapMap();
        }
        const auto viewPlane = editor_ && editor_->active() ? worldScene_.plane() : streamTile.plane;
        worldScene_.applyStreaming(world_, streaming, sceneOrigin_, scene_, viewPlane);
        if (gameplaySceneDirty_ || !streaming.loaded.empty() || !streaming.unloaded.empty()) {
            presentGameplayScene();
        }
        correctLocalPlayer();
        if (meleeEnabled()) {
            worldScene_.updateNpcs(dt, world_, sceneOrigin_, scene_);
        }
        updateFireAnimation();
        updateRemotePlayers(dt);

        for (
            const auto& failure :
            streaming.failures
        ) {
            std::cout
                << "world load failed | region="
                << failure.regionId
                << " | "
                << failure.message
                << "\n";
        }


        if (
            streaming.plan.centerChanged ||
            !streaming.loaded.empty() ||
            !streaming.unloaded.empty() ||
            !streaming.failures.empty()
        ) {
            for (
                const auto id :
                streaming.loaded
            ) {
                std::cout
                    << "world load | region="
                    << id
                    << "\n";
            }


            for (
                const auto id :
                streaming.unloaded
            ) {
                std::cout
                    << "world unload | region="
                    << id
                    << "\n";
            }


            std::cout
                << "=== WORLD STREAM ===\n"
                << "player tile   = "
                << player_.tile.x
                << ","
                << player_.tile.y
                << "\n"
                << "center region = "
                << streaming.plan.center.x
                << ","
                << streaming.plan.center.y
                << "\n"
                << "world regions = "
                << world_.loadedRegionCount()
                << "\n"
                << "render regions = "
                << worldScene_.renderedRegionCount()
                << "\n"
                << "====================\n";
        }


        updatePlayerAnimation(
            dt
        );

        syncCameraToPlayer();

        if (!editor_ || !editor_->active()) {
            updateMouseSelection();
        }

        const auto stats = render();

        ++fpsFrameCount;

        const auto fpsNow =
            Clock::now();

        const float fpsElapsed =
            std::chrono::duration<float>(
                fpsNow - fpsStart
            ).count();

        if (fpsElapsed >= 0.5f) {
            const float fps =
                static_cast<float>(
                    fpsFrameCount
                ) /
                fpsElapsed;

            std::ostringstream titleStream;

            titleStream
                << "Eldoria | "
                << static_cast<int>(fps)
                << " FPS | "
                << std::fixed
                << std::setprecision(2)
                << (1000.0f / fps)
                << " ms"
                << " | objects submitted "
                << stats.objects
                << " | draws "
                << stats.drawCalls
                << " | tris "
                << stats.triangles
                << " | models "
                << stats.uniqueModels
                << " | tex "
                << stats.uniqueTextures
                << " | sections drawn "
                << stats.sectionsDrawn
                << " | draw texture binds "
                << stats.drawTextureBinds
                << " | sampler configs "
                << stats.samplerConfigurations
                << " | upload M/T "
                << stats.modelUploads
                << "/"
                << stats.textureUploads
                << " | release M/T "
                << stats.modelReleases << "/" << stats.textureReleases
                << " | CPU M/T "
                << modelManager_.size() << "/" << textureManager_.size()
                << " | GPU M/T "
                << stats.residentModels << "/" << stats.residentTextures
                << " | GPU payload bytes "
                << stats.residentMeshBytes + stats.residentTextureBytes
                << " | shadow draws/tris " << stats.shadowDrawCalls << "/" << stats.shadowTriangles
                << " | shadow map bytes " << stats.shadowMapBytes
                << " | stale M/T "
                << stats.staleModels << "/" << stats.staleTextures;

            const std::string title =
                titleStream.str();

            std::cout
                << title
                << '\n';

            fpsStart = fpsNow;
            fpsFrameCount = 0;
        }
    }

    return 0;
}


}
