#include "../../diagnostics/Profile.h"

#include "region/RegionBuilder.h"

#include <algorithm>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

#include "region/location/LocationBuilder.h"
#include "region/terrain/TerrainBuilder.h"
#include "world/region/Region.h"

namespace eld::graphics {

namespace {

void accumulate(const eld::render::RenderModel& model, std::size_t& triangles, std::size_t& sections) {
    for (const auto& mesh : model.meshes) {
        triangles += mesh.indices.size() / 3;
        sections += mesh.sections.size();
    }
}

}

RegionBuilder::RegionBuilder(const eld::floor::FloorStore& floors, const eld::assets::model::ModelStore& models,
                             TextureLibrary& textures, ModelLibrary& modelLibrary)
    : floors_(floors), models_(models), textures_(textures), modelLibrary_(modelLibrary) {}

RegionBuildResult RegionBuilder::build(const eld::world::Region& region, eld::world::TerrainOrigin sceneOrigin,
                                      const RegionBuildOptions& options) const {
    const eld::diagnostics::Scope timing(eld::diagnostics::Stage::RegionBuild);
    if (options.plane >= eld::world::Region::PlaneCount) {
        throw std::out_of_range("RegionBuilder plane is outside the region");
    }

    RegionBuildResult result;
    const auto origin = region.origin();
    const eld::math::Vec3 offset{float(origin.x - sceneOrigin.x), 0, float(sceneOrigin.y - origin.y)};
    if (options.terrain) {
        auto& terrain = result.terrain.emplace();
        auto model = TerrainBuilder{}.build(region, options.plane, floors_, textures_, &terrain.sourcePlanes);
        terrain.object.visible = !model.meshes.empty();
        if (terrain.object.visible) {
            accumulate(model, result.stats.terrainTriangles, result.stats.terrainDrawSections);
            terrain.object.model = eld::render::RenderModel::create(std::move(model));
            terrain.object.transform.position = offset;
        }
    }

    if (!options.scenery) {
        return result;
    }

    auto locations = LocationBuilder{}.build(region, options.plane, models_, modelLibrary_);
    const auto excluded = [&](std::size_t ordinal) {
        return std::ranges::find(options.excludedPlacements, ordinal) != options.excludedPlacements.end();
    };
    std::erase_if(locations.objects, [&](const auto& placed) { return excluded(placed.locationIndex); });

    std::vector<bool> instances(region.locations().size(), false);
    for (const auto& placed : locations.objects) {
        instances[placed.locationIndex] = true;
    }
    result.stats.placements = locations.locations - locations.missingDefinitions;
    result.stats.locationParts = locations.objects.size();
    result.stats.locationVariants = locations.modelVariants;

    const LocationBatchBuilder batchBuilder;
    std::unordered_map<std::shared_ptr<const eld::render::RenderModel>, std::shared_ptr<const eld::render::RenderModel>>
        decorationModels;
    const auto groupDecoration = [&](eld::render::RenderObject& object, std::size_t ordinal) {
        if (!object.model) {
            return;
        }
        auto [cached, inserted] = decorationModels.try_emplace(object.model, object.model);
        if (inserted) {
            // Group sections in model space so each variant keeps its own transform and visibility.
            // Blended models stay in their original draw order.
            const PlacedLocation local{ordinal, {.model = object.model}};
            auto grouped = batchBuilder.build(std::span(&local, 1), {.scope = LocationBatchScope::Region});
            if (!grouped.batches.empty()) {
                cached->second = eld::render::RenderModel::create(std::move(grouped.batches.front().model));
            }
        }
        object.model = cached->second;
    };

    auto& scenery = result.scenery;
    for (auto& decoration : locations.cameraDependent) {
        const auto ordinal = decoration.locationIndex;
        if (excluded(ordinal)) {
            continue;
        }
        const auto& location = region.location(ordinal);
        const auto anchor = locationRenderTransform(region, location).position + offset;
        groupDecoration(decoration.inset, ordinal);
        groupDecoration(decoration.outset, ordinal);
        decoration.inset.transform.position = decoration.inset.transform.position + offset;
        decoration.outset.transform.position = decoration.outset.transform.position + offset;
        if (decoration.inset.model) {
            std::size_t decorationSections = 0;
            accumulate(*decoration.inset.model, result.stats.locationTriangles, decorationSections);
        }
        scenery.decorations.push_back({ordinal, location.rotation, anchor,
                                       std::move(decoration.inset), std::move(decoration.outset)});
        instances[ordinal] = true;
        ++result.stats.locationParts;
    }
    result.stats.locationInstances = std::ranges::count(instances, true);

    auto batches = batchBuilder.build(locations.objects, options.sceneryBatch);
    const auto objectCount = batches.batches.size() + batches.passthroughObjects.size();
    scenery.objects.reserve(objectCount);
    scenery.placements.reserve(objectCount);
    for (auto& batch : batches.batches) {
        accumulate(batch.model, result.stats.locationTriangles, result.stats.locationDrawSections);
        eld::render::RenderObject object{.model = eld::render::RenderModel::create(std::move(batch.model))};
        object.transform.position = offset;
        scenery.objects.push_back(std::move(object));
        scenery.placements.push_back({std::nullopt, std::move(batch.placements)});
    }
    for (auto& placed : batches.passthroughObjects) {
        if (placed.object.model) {
            accumulate(*placed.object.model, result.stats.locationTriangles, result.stats.locationDrawSections);
        }
        placed.object.transform.position = placed.object.transform.position + offset;
        scenery.objects.push_back(std::move(placed.object));
        scenery.placements.push_back({placed.locationIndex, {}});
    }
    return result;
}

}
