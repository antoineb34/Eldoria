#include "inspection/WorldInspection.h"

#include <algorithm>
#include <cmath>
#include <ranges>

#include <nlohmann/json.hpp>

#include "command/CommandExecutor.h"
#include "world/collision/Pathfinder.h"
#include "world/PlaytestSpawn.h"
#include "world/WorldRecipe.h"
#include "world/procedural/Contour.h"

namespace eld::forge {
namespace {

using nlohmann::json;

std::string_view statusName(world::PathStatus status) {
    using enum world::PathStatus;
    switch (status) {
    case Success: return "success";
    case SameTile: return "same_tile";
    case PlaneMismatch: return "plane_mismatch";
    case RegionMissing: return "region_missing";
    case CrossRegionUnsupported: return "cross_region_unsupported";
    case InvalidRegion: return "invalid_region";
    case NotFound: return "not_found";
    case BrokenParentChain: return "broken_parent_chain";
    }
    return "unknown";
}

void requireTile(world::TilePosition position) {
    if (position.x < 0 || position.x >= 16384 || position.y < 0 || position.y >= 16384 ||
        position.plane < 0 || position.plane > 3) {
        throw ForgeError(ErrorKind::Target, "Tile is outside native coordinates or planes");
    }
}

}

WorldInspection::WorldInspection(const cache::Cache& cache, const CommandSequence& recipe)
    : regions_(cache), locations_(cache), floors_(cache), session_(cache, regions_, locations_) {
    const auto* target = std::get_if<WorldTarget>(&recipe.target);
    if (!target) throw ForgeError(ErrorKind::Target,"Expected a world recipe");
    if (target->regions.size() > 16 || recipe.commands.size() > 512) {
        throw ForgeError(ErrorKind::Target,"World inspection allows up to 16 target regions and 512 commands");
    }
    CommandExecutor{}.execute(session_,recipe,&floors_);
    const auto checked = session_.validate();
    if (!checked.valid()) throw ForgeError(checked.errors.front().kind,checked.errors.front().message);
    world_ = session_.preview();
}

std::set<assets::region::RegionId> WorldInspection::execute(const CommandSequence& recipe) {
    return session_.execute(recipe, world_, &floors_);
}

void WorldInspection::undo() {
    session_.undo(world_, {}, [&](AuthoringRegionUpdate update) {
        for (auto& region : update.regions) {
            world_.insertRegion(std::move(region));
        }
    });

    // History may change the set of available regions.
    world_ = session_.preview();
}

void WorldInspection::redo() {
    session_.redo(world_, {}, [&](AuthoringRegionUpdate update) {
        for (auto& region : update.regions) {
            world_.insertRegion(std::move(region));
        }
    });

    world_ = session_.preview();
}

std::vector<assets::region::RegionId> WorldInspection::commit(
    assets::region::RegionStore& destination) {
    auto changed = session_.commit(destination);
    world_ = session_.preview();
    return changed;
}

json WorldInspection::contour(const json& arguments) const {
    for (const auto& [key,value] : arguments.items())
        if (key!="command" && key!="offset" && key!="limit")
            throw ForgeError(ErrorKind::Recipe,"Unknown contour preview option "+key);
    if (!arguments.contains("command") || arguments.at("command").value("type","")!="grade_corridor")
        throw ForgeError(ErrorKind::Recipe,"Preview expects a grade_corridor command with contour options");
    const auto command = world_recipe::readCommand(arguments.at("command"));
    const auto& route = std::get<GradeCorridor>(command);
    if (!route.contour || !route.overlay || !floors_.contains(*route.overlay) ||
        (route.underlay && !floors_.contains(*route.underlay)))
        throw ForgeError(ErrorKind::Recipe,"Contour preview requires fitted settings and valid native floors");
    const auto index = [&](const char* key, unsigned fallback, unsigned max) {
        if (!arguments.contains(key)) return fallback;
        const auto& n = arguments.at(key);
        if (!n.is_number_integer() || n<0 || n>max)
            throw ForgeError(ErrorKind::Recipe,std::string(key)+" outside the contour page range");
        return n.get<unsigned>();
    };
    const auto offset = index("offset",0,65536);
    const auto limit = index("limit",50,250);
    if (!limit) throw ForgeError(ErrorKind::Recipe,"Contour limit must be 1..250");
    const auto plan = planContour(route,session_);
    auto tiles = json::array();
    const auto end = std::min<std::size_t>(offset+limit,plan.tiles.size());
    for (std::size_t i=offset; i<end; ++i) {
        const auto& t = plan.tiles[i];
        tiles.push_back({{"x",t.position.x},{"y",t.position.y},{"shape",t.shape},
            {"rotation",world::quarterTurns(t.turn)},{"skipped",t.skipped},
            {"was_overlay",t.previousOverlay ? json(t.previousOverlay-1) : json(nullptr)},
            {"set_solid",t.solid ? json(*t.solid) : json(nullptr)}});
    }
    return {{"paint",plan.stroke.surfaces.size()},{"partial",plan.partial},{"heights",plan.stroke.heights.size()},
        {"preserved",plan.preserved},{"overwritten",plan.overwritten},{"set_solid",plan.setSolid},
        {"clear_solid",plan.clearSolid},{"tiles",std::move(tiles)},
        {"next_offset",end<plan.tiles.size() ? json(end) : json(nullptr)}};
}

json WorldInspection::tile(world::TerrainLayerPosition position, world::TileLocalPosition sample) const {
    requireTile({position.x,position.y,position.sourcePlane});
    if (!(sample.x >= 0 && sample.x <= 1 && sample.y >= 0 && sample.y <= 1)) {
        throw ForgeError(ErrorKind::Target,"Tile sample coordinates must be in [0,1]");
    }
    const auto id = *world::World::regionId(world::World::regionCoordAt({position.x,position.y,0}));
    const auto source = session_.terrainSnapshot(id);
    const auto* region = world_.region(id);
    if (!source || !region) throw ForgeError(ErrorKind::Target,"Tile lies outside the constructed world");
    const auto& native = source->tile(position.sourcePlane,{position.x % 64,position.y % 64});
    const auto& tile = region->tile(position);
    const auto corners = region->cornerHeights(position);
    const auto effective = playtestSpawn(*region,position).value();
    json placements = json::array();
    for (const auto& location : tile.locations) {
        if (const auto tracked = session_.placementAt(id,location.ordinal)) {
            placements.push_back(std::to_string(static_cast<std::uint64_t>(tracked->id)));
        }
    }
    return {{"region",id},{"absolute_tile",{position.x,position.y}},
            {"local_tile",{position.x % 64,position.y % 64}},{"source_plane",position.sourcePlane},
            {"effective_plane",effective.plane},{"playtest_spawn",{{"x",effective.x},{"y",effective.y},{"plane",effective.plane}}},
            {"native_height",native.height},{"native_flags",native.flags},
            {"underlay",tile.surface.underlay ? json(*tile.surface.underlay) : json(nullptr)},
            {"overlay",tile.surface.overlay ? json(*tile.surface.overlay) : json(nullptr)},
            {"raw_underlay",native.underlay},{"raw_overlay",native.overlay},
            {"shape",native.shape},{"rotation",native.rotation},
            {"corner_elevations",{corners.southwest,corners.southeast,corners.northeast,corners.northwest}},
            {"world_elevation",region->heightAt(position,sample)},{"blocked",region->collision.blocked(effective)},
            {"anchored_placements",placements}};
}

json WorldInspection::placements(const WorldArea& area, std::size_t limit, std::size_t offset,
                                  std::optional<PlacementId> placement, std::optional<PlacementGroupId> group) const {
    requireTile({area.x,area.y,area.plane});
    if (area.width <= 0 || area.height <= 0 || area.width > 16384 - area.x ||
        area.height > 16384 - area.y || !limit || limit > 250) {
        throw ForgeError(ErrorKind::Target,"Invalid placement query bounds or page size");
    }
    const PlacementGroup* members = nullptr;
    if (group) {
        const auto found = session_.groups().find(*group);
        if (found == session_.groups().end()) throw ForgeError(ErrorKind::Target,"Placement group is absent");
        members = &found->second;
    }
    auto ids = world_.loadedRegionIds();
    std::ranges::sort(ids);
    json entries = json::array(), next, bounds;
    std::size_t seen = 0;
    for (const auto id : ids) {
        for (const auto& loc : world_.region(id)->locations()) {
            if (loc.sourcePlane != area.plane || loc.tile.x >= area.x + area.width ||
                loc.tile.x + loc.footprintWidth <= area.x || loc.tile.y >= area.y + area.height ||
                loc.tile.y + loc.footprintLength <= area.y) continue;
            const auto tracked = session_.placementAt(id,loc.ordinal);
            if (!tracked || (placement && tracked->id != *placement) ||
                (members && std::ranges::find(members->members,tracked->id) == members->members.end())) continue;

            const std::array footprint{loc.tile.x,loc.tile.y,loc.tile.x + loc.footprintWidth,loc.tile.y + loc.footprintLength};
            if (bounds.is_null()) bounds = footprint;
            else for (int i=0; i<4; ++i) {
                const auto previous = bounds[i].get<int>();
                bounds[i] = i < 2 ? std::min(previous,footprint[i]) : std::max(previous,footprint[i]);
            }
            if (seen++ < offset) continue;
            if (entries.size() == limit) { next = offset + limit; continue; }
            json entry{{"id",std::to_string(static_cast<std::uint64_t>(tracked->id))},{"identity","session_placement"},
                       {"region",id},{"definition",loc.id},{"definition_resolved",bool(loc.definition)},
                       {"anchor",{loc.tile.x,loc.tile.y}},{"local",{loc.tile.x % 64,loc.tile.y % 64}},
                       {"source_plane",loc.sourcePlane},{"effective_plane",loc.tile.plane},
                       {"position",{loc.position.x,loc.position.z,loc.position.y}},{"shape",loc.shape},
                       {"rotation",loc.rotation},{"footprint",footprint},{"solid",loc.solid}};
            if (const auto* current = session_.groupFor(tracked->id)) {
                entry["group"] = {{"id",std::to_string(static_cast<std::uint64_t>(current->id))},{"label",current->name},
                                   {"label_source","authored"}};
            }
            entries.push_back(std::move(entry));
        }
    }
    return {{"placements",entries},{"next_offset",next},{"footprint_bounds",bounds},{"total",seen}};
}

json WorldInspection::path(world::TilePosition source, world::TilePosition destination) const {
    requireTile(source);
    requireTile(destination);
    const world::PathBounds bounds{std::max(0,std::min(source.x,destination.x)-32),
                                   std::max(0,std::min(source.y,destination.y)-32),
                                   std::min(16384,std::max(source.x,destination.x)+33),
                                   std::min(16384,std::max(source.y,destination.y)+33)};
    if ((bounds.maxX - bounds.minX) * (bounds.maxY - bounds.minY) > 65536) {
        throw ForgeError(ErrorKind::Target,"Path search rectangle exceeds 65536 tiles");
    }
    const auto path = world::Pathfinder{}.findPath(world_,source,destination,bounds);
    json steps = json::array();
    for (const auto& step : path.tiles) steps.push_back({step.x,step.y,step.plane});
    return {{"status",statusName(path.status)},{"steps",path.steps},{"turns",path.turns},{"tiles",steps},
            {"search_bounds",{bounds.minX,bounds.minY,bounds.maxX,bounds.maxY}}};
}

json WorldInspection::regions(std::string_view groupLabel) const {
    if (groupLabel.size() > 256) throw ForgeError(ErrorKind::Target,"Group label filter exceeds 256 bytes");
    auto loaded = world_.loadedRegionIds();
    std::ranges::sort(loaded);
    std::vector<std::uint16_t> dirty;
    for (const auto& draft : session_.drafts()) dirty.push_back(draft.region.id);
    json groups = json::array();
    for (const auto& [id, group] : session_.groups()) {
        if (group.name.find(groupLabel) == std::string::npos) continue;
        groups.push_back({{"id",std::to_string(static_cast<std::uint64_t>(id))},{"label",group.name},
                          {"label_source","authored"},{"members",group.members.size()}});
    }
    return {{"target",session_.target().regions},{"loaded",loaded},{"dirty",dirty},{"groups",groups}};
}

}
