#include <array>
#include <cstdint>
#include <cstdlib>

#include <catch2/catch_test_macros.hpp>
#include <glad/gl.h>

#include "WorldScene.h"
#include "map/RegionProvider.h"
#include "render/backend/opengl/OpenGLRenderer.h"
#include "render/camera/LitWorldCamera.h"
#include "sdl/SdlOpenGLContext.h"

namespace {

using eld::render::opengl::OpenGLRenderer;

void checkPileCycle(eld::client::WorldScene& view, const eld::item::ItemLoader& items,
                    const eld::world::World& world, eld::render::RenderScene& scene,
                    const eld::render::ModelManager& models, OpenGLRenderer& renderer,
                    OpenGLRenderer::WorldPreset preset) {
    constexpr eld::world::TerrainOrigin Origin{3200, 3200};
    constexpr eld::world::TilePosition DropTile{3234, 3230, 0};
    const OpenGLRenderer::FrameOptions options{.worldPreset = preset};
    const auto baseline = renderer.render(scene, options);
    const auto staticModels = models.size();
    const auto staticSlots = scene.objects.size();

    for (std::uint32_t id = 1; id <= 12; ++id) {
        CAPTURE(id);
        const std::array pile{eld::client::VisibleGroundPile{id, 4, 1, DropTile}};
        view.presentConfirmed({}, pile, items, world, Origin, scene);
        REQUIRE(scene.objects.size() == staticSlots + 1);
        REQUIRE(models.size() == staticModels + 1);
        const auto handle = scene.objects.back().model;
        const auto dropped = renderer.render(scene, options);
        CHECK(dropped.modelUploads == 1);
        CHECK(dropped.residentModels == baseline.residentModels + 1);
        CHECK(dropped.residentMeshBytes > baseline.residentMeshBytes);

        for (int snapshot = 0; snapshot < 8; ++snapshot) {
            view.presentConfirmed({}, pile, items, world, Origin, scene);
            CHECK(scene.objects.size() == staticSlots + 1);
            CHECK(scene.objects.back().model == handle);
            CHECK(models.size() == staticModels + 1);
            const auto unchanged = renderer.render(scene, options);
            CHECK(unchanged.modelUploads == 0);
            CHECK(unchanged.modelReleases == 0);
            CHECK(unchanged.textureUploads == 0);
            CHECK(unchanged.residentModels == dropped.residentModels);
            CHECK(unchanged.residentMeshBytes == dropped.residentMeshBytes);
            CHECK(unchanged.residentTextureBytes == dropped.residentTextureBytes);
        }

        view.presentConfirmed({}, {}, items, world, Origin, scene);
        CHECK_FALSE(models.isValid(handle));
        CHECK_FALSE(scene.objects.back().visible);
        CHECK(models.size() == staticModels);
        const auto pickedUp = renderer.render(scene, options);
        CHECK(pickedUp.modelReleases == 1);
        CHECK(pickedUp.residentModels == baseline.residentModels);
        CHECK(pickedUp.residentMeshBytes == baseline.residentMeshBytes);
        CHECK(pickedUp.staleModels == 0);
        CHECK(glGetError() == GL_NO_ERROR);
    }
}

} // namespace

TEST_CASE("Ground pile resources stay bounded through repeated drops and unchanged snapshots") {
    const auto* cachePath = std::getenv("ELDORIA_GPU_TEST_CACHE");
    if (!cachePath) {
        SKIP("Set ELDORIA_GPU_TEST_CACHE to a native cache and use an isolated software OpenGL display");
    }

    eld::host::SdlOpenGLContext context("Ground pile resource test", 160, 120);
    REQUIRE(context.valid());
    REQUIRE(gladLoadGL(reinterpret_cast<GLADloadfunc>(SDL_GL_GetProcAddress)) != 0);

    const eld::cache::Cache cache(cachePath);
    const eld::floor::FloorLoader floors(cache);
    const eld::location::LocationLoader locations(cache);
    const eld::item::ItemLoader items(cache);
    const eld::texture::TextureLoader textureAssets(cache);
    const eld::map::MapLoader maps(cache);
    eld::model::ModelLoader models(cache);
    eld::render::ModelManager renderModels;
    eld::render::TextureManager renderTextures;
    eld::graphics::TextureSystem textureSystem(textureAssets, renderTextures);
    eld::graphics::ModelSystem modelSystem(models, textureSystem, renderModels);
    OpenGLRenderer renderer(renderModels, renderTextures, OpenGLRenderer::Style::LitWorld);
    eld::client::WorldScene view(floors, locations, models, textureSystem, modelSystem, renderModels);

    eld::world::World world;
    world.insertRegion(eld::runtime::map::RegionProvider(maps, locations).load(12850));
    const std::array bindings{eld::client::GroundItemSceneBinding{4, 1511}};
    view.setGroundItemBindings(bindings);
    eld::render::RenderScene scene;
    scene.camera.viewportWidth = 160;
    scene.camera.viewportHeight = 120;
    scene.camera.nearPlane = 0.3f;
    scene.camera.farPlane = 18.0f;
    scene.camera.rotation = {-0.53f, 0.0f, 0.0f};
    scene.camera.position = eld::math::Vec3{34.5f, 1.4f, -30.5f}
        - eld::render::opengl::buildLitWorldCamera(scene.camera).forward * 6.0f;
    view.buildLoadedRegions(world, {3200, 3200}, scene);
    checkPileCycle(view, items, world, scene, renderModels, renderer, OpenGLRenderer::WorldPreset::Classic);

    view.reset();
    scene.objects.clear();
    view.buildLoadedRegions(world, {3200, 3200}, scene);
    checkPileCycle(view, items, world, scene, renderModels, renderer,
                   OpenGLRenderer::WorldPreset::EnhancedClassic);
}
