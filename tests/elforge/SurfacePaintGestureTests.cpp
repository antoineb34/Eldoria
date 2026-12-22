#include "authoring/terrain/SurfacePaintGesture.h"

#include <catch2/catch_test_macros.hpp>

#include "views/map/MapViewState.h"
#include "render/camera/Projection.h"

using namespace eld;

TEST_CASE("A surface stroke is deduplicated across seams and stops at gaps or a different layer",
          "[unit][world-tools][elforge]") {
    using forge::SurfaceOperation;
    elforge::SurfacePaintGesture stroke{0, 7, 2, 2, SurfaceOperation::PaintOverlay, 0};
    stroke.move({63, 63, 2});
    // All sides of the seam survive. Revisiting a tile does not apply the
    // same operation twice (especially important for relative rotations).
    stroke.move({63, 63, 2});
    REQUIRE(stroke.tiles.size() == 5);
    const auto edits = stroke.commands();
    REQUIRE(edits.size() == 3);
    const auto& row = std::get<forge::EditSurface>(edits[1]);
    const auto& area = std::get<forge::WorldArea>(row.samples);
    REQUIRE((area.x == 62 && area.y == 63 && area.width == 3 &&
            area.height == 1 && area.plane == 2));
    REQUIRE((row.operation == SurfaceOperation::PaintOverlay && row.value == 0));
    REQUIRE(std::get<forge::WorldArea>(std::get<forge::EditSurface>(edits[2]).samples).y == 64);

    elforge::SurfacePaintGesture line{257, 8, 0, 1, SurfaceOperation::ClearSurface, 1};
    line.move({70, 70, 0});
    line.move({65, 70, 0});
    REQUIRE((line.tiles.size() == 6 && line.commands().size() == 1));
    line.move({64, 70, 1});
    line.move({65, 80, 0});
    REQUIRE((line.tiles.size() == 7 && line.commands().size() == 2));
    line.cursor.reset(); // Leaving the viewport suspends interpolation.
    line.move({65, 90, 0});
    REQUIRE((line.tiles.size() == 8 && line.commands().size() == 3));
}

TEST_CASE("Map picking resolves empty ground and the foreground bridge source layer", "[unit][world-tools][elforge]") {
    elforge::MapViewState map{.region=world::Region{0x0205}};
    map.scene.objects.resize(4);
    map.terrainObjectIndices = {0,1,2,3};
    elforge::updateMapViewScene(map,0,true,true,0.2f,1.3f,82.f,850,600);
    const auto pick = [&](float east, float north, float elevation) {
        const auto& camera = map.scene.camera;
        const auto p = render::projectPoint({east-32,elevation,north-32}, render::buildViewMatrix(camera),
                                             render::buildProjectionMatrix(camera),camera);
        return elforge::pickMapTerrain(map,0,p.x,p.y);
    };
    REQUIRE(pick(63.5f,50.25f,0) == (world::TerrainLayerPosition{191,370,0}));
    CHECK_FALSE(pick(64.25f,50.25f,0));
    CHECK_FALSE(pick(-.25f,12.5f,0));
    render::RenderModel model;
    for (float height : {0.f,4.f}) {
        render::RenderMesh part;
        part.vertices = {{{0,height,0}},{{1,height,0}},{{1,height,1}},{{0,height,1}}};
        part.indices = {0,1,2,0,2,3};
        model.meshes.push_back(std::move(part));
    }
    map.scene.objects[0].model = render::RenderModel::create(std::move(model));
    map.terrainSourcePlanes[0] = {0,1};
    elforge::updateMapViewScene(map,0,true,true,0.2f,1.3f,82.f,850,600);
    CHECK(pick(32.5f,32.5f,4) == (world::TerrainLayerPosition{160,352,1}));
}
