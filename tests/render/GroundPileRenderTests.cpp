#include "sprite/SpriteBuilder.h"
#include <array>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <glad/gl.h>

#include "WorldScene.h"
#include "interface/CanvasRenderer.h"
#include "interface/NativeCanvasAssets.h"
#include "world/region/RegionLoader.h"
#include "FixtureEnvironment.h"
#include "render/backend/opengl/OpenGLRenderer.h"
#include "render/camera/CameraView.h"
#include "platform/Window.h"
#include "render/backend/opengl/Context.h"
#include "image/texture/TextureStore.h"

namespace {

using eld::render::opengl::OpenGLRenderer;

void checkPileCycle(eld::client::WorldScene& view, const eld::item::ItemStore& items,
                    const eld::world::World& world, eld::render::Scene& scene,
                    OpenGLRenderer& renderer,
                    bool useEnvironment) {
    constexpr eld::world::TerrainOrigin Origin{3200, 3200};
    constexpr eld::world::TilePosition DropTile{3234, 3230, 0};
    if (useEnvironment) {
        scene.environment = eld::test::FixtureEnvironment;
    } else {
        scene.environment.reset();
    }
    const OpenGLRenderer::FrameOptions options{};
    const auto baseline = renderer.render(scene, options);
    const auto staticSlots = scene.objects.size();

    for (std::uint32_t id = 1; id <= 12; ++id) {
        CAPTURE(id);
        const std::array pile{eld::client::VisibleGroundPile{id, 4, 1, DropTile}};
        view.presentConfirmed({}, pile, items, world, Origin, scene);
        REQUIRE(scene.objects.size() == staticSlots + 1);
        REQUIRE(scene.objects.back().model);
        const std::weak_ptr<const eld::render::Model> model = scene.objects.back().model;
        const auto dropped = renderer.render(scene, options);
        CHECK(dropped.modelUploads == 1);
        CHECK(dropped.residentModels == baseline.residentModels + 1);
        CHECK(dropped.residentMeshBytes > baseline.residentMeshBytes);

        for (int snapshot = 0; snapshot < 8; ++snapshot) {
            view.presentConfirmed({}, pile, items, world, Origin, scene);
            CHECK(scene.objects.size() == staticSlots + 1);
            CHECK(scene.objects.back().model == model.lock());
            const auto unchanged = renderer.render(scene, options);
            CHECK(unchanged.modelUploads == 0);
            CHECK(unchanged.modelReleases == 0);
            CHECK(unchanged.textureUploads == 0);
            CHECK(unchanged.residentModels == dropped.residentModels);
            CHECK(unchanged.residentMeshBytes == dropped.residentMeshBytes);
            CHECK(unchanged.residentTextureBytes == dropped.residentTextureBytes);
        }

        view.presentConfirmed({}, {}, items, world, Origin, scene);
        CHECK(model.expired());
        CHECK_FALSE(scene.objects.back().visible);
        CHECK_FALSE(scene.objects.back().model);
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

    eld::platform::Window window("Ground pile resource test", 160, 120,
        eld::platform::GraphicsApi::OpenGL, eld::platform::Window::Mode::Offscreen);
    eld::render::opengl::Context context(window);
    REQUIRE(context.native() != nullptr);
    REQUIRE(GLAD_GL_VERSION_3_3 != 0);

    const eld::cache::Cache cache(cachePath);
    const eld::floor::FloorStore floors(cache);
    const eld::location::LocationStore locations(cache);
    const eld::item::ItemStore items(cache);
    const eld::assets::image::TextureStore textureAssets(cache);
    const eld::assets::region::RegionStore maps(cache);
    eld::assets::model::ModelStore models(cache);
    eld::graphics::TextureLibrary textureLibrary(textureAssets);
    eld::graphics::ModelLibrary modelLibrary(models, textureLibrary);
    OpenGLRenderer renderer(OpenGLRenderer::Style::LitWorld);
    eld::client::WorldScene view(floors, models, textureLibrary, modelLibrary);

    eld::world::World world;
    world.insertRegion(eld::world::RegionLoader(maps, locations).load(*maps.read(12850)));
    const std::array bindings{eld::client::GroundItemSceneBinding{4, 1511}};
    view.setGroundItemBindings(bindings);
    eld::render::Scene scene;
    scene.camera.viewportWidth = 160;
    scene.camera.viewportHeight = 120;
    scene.camera.nearPlane = 0.3f;
    scene.camera.farPlane = 18.0f;
    scene.camera.rotation = {-0.53f, 0.0f, 0.0f};
    scene.camera.position = eld::math::Vec3{34.5f, 1.4f, -30.5f}
        - eld::render::buildCameraView(scene.camera).forward * 6.0f;
    view.buildLoadedRegions(world, {3200, 3200}, scene);
    checkPileCycle(view, items, world, scene, renderer, false);

    view.reset();
    scene.objects.clear();
    view.buildLoadedRegions(world, {3200, 3200}, scene);
    checkPileCycle(view, items, world, scene, renderer,
                   true);
}

TEST_CASE("LitWorld combat anchor lands on the composed drawable in both presets") {
    const auto* cachePath = std::getenv("ELDORIA_GPU_TEST_CACHE");
    if (!cachePath) {
        SKIP("Set ELDORIA_GPU_TEST_CACHE and use an isolated software OpenGL context");
    }
    constexpr int Width = 1670;
    constexpr int Height = 1077;
    eld::platform::Window window("Combat anchor drawable test", Width, Height,
        eld::platform::GraphicsApi::OpenGL, eld::platform::Window::Mode::Offscreen);
    eld::render::opengl::Context context(window);
    REQUIRE(context.native() != nullptr);
    REQUIRE(GLAD_GL_VERSION_3_3 != 0);

    const eld::cache::Cache cache(cachePath);
    const eld::floor::FloorStore floors(cache);
    const eld::location::LocationStore locations(cache);
    const eld::assets::image::TextureStore textureAssets(cache);
    eld::assets::model::ModelStore models(cache);
    eld::graphics::TextureLibrary textureLibrary(textureAssets);
    eld::graphics::ModelLibrary modelLibrary(models, textureLibrary);
    eld::client::WorldScene view(floors, models, textureLibrary, modelLibrary);
    eld::client::CanvasRenderer canvas;

    eld::render::Model marker;
    auto& material = marker.materials.emplace_back();
    material.doubleSided = true;
    material.unlit = true;
    auto& mesh = marker.meshes.emplace_back();
    mesh.vertices.resize(4);
    mesh.vertices[0].position = {-0.05f, -0.05f, 0};
    mesh.vertices[1].position = {0.05f, -0.05f, 0};
    mesh.vertices[2].position = {0.05f, 0.05f, 0};
    mesh.vertices[3].position = {-0.05f, 0.05f, 0};
    for (auto& vertex : mesh.vertices) {
        vertex.color = {1.0f, 0.0f, 0.0f, 1.0f};
    }
    mesh.indices = {0, 1, 2, 0, 2, 3};
    mesh.sections = {{0, 6, 0}};
    eld::render::Scene scene;
    scene.objects.push_back({eld::render::Model::create(std::move(marker)), {.position = {0.6f, 0.34f, -4.0f}}});
    scene.camera.rotation = {-0.07f, 0.1f, 0.0f};
    const eld::client::ClassicLayout layout;

    for (const auto [width, height] : {std::pair{765, 503}, std::pair{Width, Height}}) {
        CAPTURE(width, height);
        eld::client::CanvasTransform transform;
        transform.resize(width, height, width, height);
        const auto viewport = transform.drawable(layout.world);
        scene.camera.viewportWidth = viewport.width;
        scene.camera.viewportHeight = viewport.height;
        const auto anchor = view.actorViewportAnchor(scene, 0);
        REQUIRE(anchor);
        const int x = viewport.x + static_cast<int>(anchor->x);
        const int y = viewport.y + static_cast<int>(anchor->y);

        for (const bool useEnvironment : {false, true}) {
            CAPTURE(useEnvironment);
            if (useEnvironment) {
                scene.environment = eld::test::FixtureEnvironment;
            } else {
                scene.environment.reset();
            }
            OpenGLRenderer renderer(OpenGLRenderer::Style::LitWorld);
            canvas.beginWorld(viewport.width, viewport.height);
            const auto frame = renderer.render(scene, {});
            REQUIRE(frame.triangles == 2);
            canvas.beginFrame(transform);
            canvas.drawWorld(layout.world);
            canvas.endFrame();
            std::array<unsigned char, 4> pixel{};
            glReadPixels(x, height - 1 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
            CHECK(glGetError() == GL_NO_ERROR);
            CHECK(pixel[0] > 150);
            CHECK(pixel[1] < 35);
            CHECK(pixel[2] < 35);
        }
    }
}

TEST_CASE("The native damage hitsplat draws the red cache frame and a white amount") {
    const auto* cachePath = std::getenv("ELDORIA_GPU_TEST_CACHE");
    if (!cachePath) {
        SKIP("Set ELDORIA_GPU_TEST_CACHE and use an isolated software OpenGL context");
    }
    constexpr int Width = 765;
    constexpr int Height = 503;
    constexpr int X = 260;
    constexpr int Y = 170;
    eld::platform::Window window("Native hitsplat test", Width, Height,
        eld::platform::GraphicsApi::OpenGL, eld::platform::Window::Mode::Offscreen);
    eld::render::opengl::Context context(window);
    REQUIRE(context.native() != nullptr);
    REQUIRE(GLAD_GL_VERSION_3_3 != 0);

    const eld::cache::Cache cache(cachePath);
    const eld::font::FontStore fonts(cache);
    const eld::assets::image::SpriteStore sprites(cache, eld::assets::image::SpriteArchive::Media);
    eld::client::NativeCanvasAssets native(fonts, sprites);
    eld::client::CanvasRenderer canvas;
    eld::client::CanvasTransform transform;
    transform.resize(Width, Height, Width, Height);
    canvas.beginWorld(Width, Height);
    canvas.beginFrame(transform);
    native.damageHitmark(canvas, X, Y, "4");
    canvas.endFrame();

    const auto red = eld::graphics::SpriteBuilder{}.build(*sprites.read("hitmarks.dat"), 1);
    std::vector<eld::graphics::Rgba> pixels(red.pixels.size());
    glReadPixels(X - red.width / 2, Height - (Y - red.height / 2 + red.height),
                 red.width, red.height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    REQUIRE(glGetError() == GL_NO_ERROR);
    int nativePixels = 0;
    int whitePixels = 0;
    for (int y = 0; y < red.height; ++y) {
        for (int x = 0; x < red.width; ++x) {
            const auto source = red.pixels[y * red.width + x];
            const auto pixel = pixels[(red.height - 1 - y) * red.width + x];
            nativePixels += source.alpha == 255 && source.red > source.green && source.red > source.blue &&
                pixel.red == source.red && pixel.green == source.green && pixel.blue == source.blue;
            whitePixels += pixel.red == 255 && pixel.green == 255 && pixel.blue == 255;
        }
    }
    CHECK(nativePixels > 250);
    CHECK(whitePixels > 4);
}
