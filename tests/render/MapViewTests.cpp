#include <algorithm>
#include <array>
#include <cstdlib>

#include <catch2/catch_test_macros.hpp>

#include "Assets.h"
#include "region/RegionBuilder.h"
#include "render/camera/Projection.h"
#include "render/picking/ScenePicker.h"
#include "render/picking/SceneRay.h"
#include "views/map/MapView.h"
#include "world/region/RegionLoader.h"

namespace {

constexpr std::uint16_t PreviewRegion = 11828;

bool mapsTo(const eld::graphics::RegionSceneryBuild &scenery, std::size_t ordinal) {
    return std::ranges::any_of(scenery.placements, [ordinal](const auto &placement) {
        return placement.direct == ordinal || std::ranges::any_of(placement.ranges, [ordinal](const auto &range) {
            return range.locationIndex == ordinal;
        });
    });
}

}

TEST_CASE("Region builder preserves terrain source layers and native picking ordinals", "[region-graphics]") {
    const auto *path = std::getenv("ELDORIA_MINIMAP_TEST_CACHE");
    if (!path) {
        SKIP("Set ELDORIA_MINIMAP_TEST_CACHE to the native review cache");
    }
    eld::asset::Assets assets(path);
    eld::graphics::TextureLibrary textures(assets.textures);
    eld::graphics::ModelLibrary library(assets.models, textures);
    const eld::world::RegionLoader loader(assets.regions, assets.locations);
    auto data = *assets.regions.read(PreviewRegion);
    data.tile(0, {0, 0}).underlay = 1;
    data.tile(1, {0, 0}).underlay = 1;
    data.tile(1, {0, 0}).flags |= eld::assets::region::tileFlagMask(eld::assets::region::TileFlag::Bridge);
    const auto region = loader.load(data);
    const eld::graphics::RegionBuilder builder(assets.floors, assets.models, textures, library);
    const auto result = builder.build(region, region.origin());

    REQUIRE(result.terrain);
    REQUIRE(result.terrain->object.model);
    CHECK(result.terrain->sourcePlanes.size() == result.terrain->object.model->meshes.size());
    CHECK(std::ranges::find(result.terrain->sourcePlanes, 0) != result.terrain->sourcePlanes.end());
    CHECK(std::ranges::find(result.terrain->sourcePlanes, 1) != result.terrain->sourcePlanes.end());
    REQUIRE(result.scenery.placements.size() == result.scenery.objects.size());

    const auto batch = std::ranges::find_if(result.scenery.placements, [](const auto &placement) {
        return !placement.ranges.empty();
    });
    REQUIRE(batch != result.scenery.placements.end());
    const auto objectIndex = batch - result.scenery.placements.begin();
    const auto indexCount = result.scenery.objects.at(objectIndex).model->meshes.front().indices.size();
    for (const auto &range : batch->ranges) {
        CHECK(range.firstIndex + range.indexCount <= indexCount);
        CHECK(region.location(range.locationIndex).ordinal == range.locationIndex);
        CHECK(region.location(range.locationIndex).tile.plane == 0);
    }
    const std::array excluded{batch->ranges.front().locationIndex};
    const auto rebuild = builder.build(region, region.origin(), {.terrain = false, .excludedPlacements = excluded});
    CHECK_FALSE(rebuild.terrain);
    CHECK(mapsTo(result.scenery, excluded.front()));
    CHECK_FALSE(mapsTo(rebuild.scenery, excluded.front()));
    CHECK(result.stats.locationTriangles > rebuild.stats.locationTriangles);
}

TEST_CASE("ElForge map preview keeps plane visibility, decoration switching and ordinal selection", "[elforge-map]") {
    const auto *path = std::getenv("ELDORIA_MINIMAP_TEST_CACHE");
    if (!path) {
        SKIP("Set ELDORIA_MINIMAP_TEST_CACHE to the native review cache");
    }
    eld::asset::Assets assets(path);
    eld::graphics::TextureLibrary textures(assets.textures);
    eld::graphics::ModelLibrary library(assets.models, textures);
    const eld::elforge::MapView preview(assets.regions, assets.floors, assets.locations, assets.models, library, textures);
    const auto index = eld::assets::region::RegionStore(eld::cache::Cache(path)).index();
    REQUIRE(index.find(PreviewRegion));
    auto view = preview.build(*index.find(PreviewRegion));
    REQUIRE(view.region.id == PreviewRegion);
    REQUIRE_FALSE(view.cameraVariants.empty());
    CHECK(view.stats.terrainTriangles > 0);
    CHECK(view.stats.locModelVariants > 0);
    CHECK(view.stats.cameraDependentParts == view.cameraVariants.size());

    // Native preview baseline for this region at the two fixed camera angles.
    constexpr std::array firstInsetCounts{4, 10, 10, 0};
    constexpr std::array secondInsetCounts{5, 7, 6, 0};
    constexpr std::array decorationDraws{18u, 30u, 28u, 0u};
    const auto visibleDecorationDraws = [&] {
        std::size_t draws = 0;
        for (const auto &pair : view.cameraVariants) {
            for (const auto index : {pair.insetObject, pair.outsetObject}) {
                const auto &object = view.scene.objects.at(index);
                if (object.visible) {
                    for (const auto &mesh : object.model->meshes) {
                        draws += mesh.sections.size();
                    }
                }
            }
        }
        return draws;
    };
    for (std::size_t plane = 0; plane < eld::world::Region::PlaneCount; ++plane) {
        eld::elforge::updateMapViewScene(view, plane, true, true, 0.75f, 0.62f, 82.0f, 512, 384);
        for (std::size_t level = 0; level < eld::world::Region::PlaneCount; ++level) {
            CHECK(view.scene.objects[view.terrainObjectIndices[level]].visible == (level == plane));
            REQUIRE_FALSE(view.locObjectIndices[level].empty());
            for (const auto index : view.locObjectIndices[level]) {
                CHECK(view.scene.objects[index].visible == (level == plane));
            }
        }

        int firstInsetCount = 0;
        for (const auto &pair : view.cameraVariants) {
            const bool inset = view.scene.objects.at(pair.insetObject).visible;
            const bool outset = view.scene.objects.at(pair.outsetObject).visible;
            CHECK(static_cast<int>(inset) + static_cast<int>(outset) == (pair.scenePlane == plane ? 1 : 0));
            CHECK(view.region.location(pair.locationOrdinal).shape == 8);
            CHECK(view.scene.objects.at(pair.insetObject).model == view.scene.objects.at(pair.outsetObject).model);
            firstInsetCount += inset;
        }
        CHECK(firstInsetCount == firstInsetCounts[plane]);
        CHECK(visibleDecorationDraws() == decorationDraws[plane]);

        eld::elforge::updateMapViewScene(view, plane, true, true, 3.89159265f, 0.62f, 82.0f, 512, 384);
        const auto secondInsetCount = std::ranges::count_if(view.cameraVariants, [&](const auto &pair) {
            return view.scene.objects.at(pair.insetObject).visible;
        });
        CHECK(secondInsetCount == secondInsetCounts[plane]);
        CHECK(visibleDecorationDraws() == decorationDraws[plane]);
    }

    constexpr std::size_t plane = 1;
    eld::elforge::updateMapViewScene(view, plane, false, true, 0.75f, 0.62f, 82.0f, 512, 384);
    const auto &camera = view.scene.camera;
    const auto transform = eld::render::buildViewMatrix(camera);
    const auto projection = eld::render::buildProjectionMatrix(camera);

    std::size_t verified = 0;

    std::size_t projected = 0;



    for (const auto& range : view.pickRanges) {

        const auto& object =
            view.scene.objects.at(range.object);

        if (!object.visible || !object.model)
            continue;

        const auto& location =
            view.region.location(range.ordinal);

        if (location.tile.plane !=
                static_cast<int>(plane))
            continue;

        const auto& mesh =
            object.model->meshes.at(range.mesh);

        const auto matrix =
            eld::render::buildModelMatrix(
                object.transform);

        const auto endIndex = std::min(
            mesh.indices.size(),
            range.firstIndex + range.indexCount);

        for (std::size_t i = range.firstIndex;
             i + 2 < endIndex; i += 3) {

            const auto a =
                mesh.vertices[mesh.indices[i]].position;
            const auto b =
                mesh.vertices[mesh.indices[i + 1]].position;
            const auto c =
                mesh.vertices[mesh.indices[i + 2]].position;

            const auto center =
                matrix.transformPoint(
                    (a + b + c) * (1.0f / 3.0f));

            const auto point =
                eld::render::projectPoint(
                    center, transform, projection, camera);

            if (point.depth < camera.nearPlane ||
                point.depth >= camera.farPlane ||
                point.x < 0 || point.x >= 512 ||
                point.y < 0 || point.y >= 384)
                continue;

            ++projected;

            if (projected == 1) {
                const auto ray =
                    eld::render::makePreviewSceneRay(
                        camera, point.x, point.y);

                REQUIRE(ray);

                const auto reconstructed =
                    ray->origin +
                    ray->direction * point.depth;

                const auto error =
                    (reconstructed - center).length();

                INFO("Projection/ray error: " << error);
                REQUIRE(error < 0.001f);
            }

            const auto hit =
                eld::render::ScenePicker{}.pick(
                    view.scene, point.x, point.y,
                    eld::render::PickingProjection::ModelPreview);

            if (!hit ||
                hit->objectIndex != range.object ||
                hit->meshIndex != range.mesh ||
                hit->firstIndex < range.firstIndex ||
                hit->firstIndex - range.firstIndex >=
                    range.indexCount)
                continue;

            CHECK(eld::elforge::pickMapLocation(
                view, plane, point.x, point.y)
                    == range.ordinal);

            ++verified;
            break;
        }

        if (verified >= 16)
            break;
    }


    REQUIRE(verified >= 16);

    eld::elforge::updateMapViewScene(
        view, plane, false, false,
        0.75f, 0.62f, 82.0f, 512, 384);

    CHECK_FALSE(eld::elforge::pickMapLocation(
        view, plane, 256, 192));

}
