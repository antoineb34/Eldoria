#include "world/WorldSelection.h"
#include "../../../../diagnostics/Profile.h"

#include "WorldSession.h"
#include "world/PlaytestSnapshot.h"
#include "publication/CacheFingerprint.h"
#include "world/location/LocationLoader.h"

#include <cstdlib>
#include <cerrno>
#include <system_error>
#include <iostream>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <limits>
#include <ranges>
#include <type_traits>

#include "archive/ArchiveReader.h"
#include "cache/NativeLayout.h"
#include "command/CommandSequence.h"
#include "definition/floor/FloorStore.h"
#include "definition/location/LocationStore.h"
#include "region/RegionDecoder.h"
#include "world/procedural/Contour.h"
#include "world/procedural/ProceduralTerrain.h"
#include "world/procedural/ProceduralPlacement.h"

namespace eld::forge {
namespace {

using assets::region::RegionId;
using NativeRegion = assets::region::Region;
using world::TerrainLayerPosition;
using world::World;

constexpr int NativeSize = 256 * NativeRegion::Size;
constexpr std::size_t MaxSamples = 64 * NativeRegion::Size * NativeRegion::Size;

void checkArea(const WorldArea& area)
{
    if (area.x < 0 || area.y < 0 || area.x >= NativeSize || area.y >= NativeSize ||
        area.width <= 0 || area.width > NativeSize - area.x ||
        area.height <= 0 || area.height > NativeSize - area.y ||
        area.plane < 0 || area.plane >= 4 ||
        std::size_t(area.width) * area.height > MaxSamples) {
        throw ForgeError(ErrorKind::Selection, "World area is outside the native grid or too large");
    }
}

bool includes(const WorldArea& area, TerrainLayerPosition point)
{
    return point.sourcePlane == area.plane && point.x >= area.x && point.x < area.x + area.width &&
           point.y >= area.y && point.y < area.y + area.height;
}

auto samplesIn(const WorldArea& area)
{
    checkArea(area);
    std::vector<TerrainLayerPosition> result;
    result.reserve(std::size_t(area.width) * area.height);
    for (int x = area.x; x < area.x + area.width; ++x) {
        for (int y = area.y; y < area.y + area.height; ++y) result.push_back({x, y, area.plane});
    }
    return result;
}

RegionId owner(TerrainLayerPosition point)
{
    if (point.x < 0 || point.y < 0 || point.x >= NativeSize || point.y >= NativeSize ||
        point.sourcePlane < 0 || point.sourcePlane >= 4) {
        throw ForgeError(ErrorKind::Selection, "World position is outside the native grid");
    }
    return *World::regionId({point.x / 64, point.y / 64});
}

TerrainCellFields cell(const NativeRegion::Tile& tile)
{
    return {tile.underlay, tile.overlay, tile.shape, world::QuarterTurn(tile.rotation), tile.flags};
}

auto definitionTables(const cache::Cache& cache)
{
    const auto archive = archive::ArchiveReader{}.read(cache.open(cache::IndexId::Config), 2);
    auto locations = location::LocationStore::nativeTableBytes(archive);
    auto floors = floor::FloorStore::nativeTableBytes(archive);
    return std::array{std::move(locations[0]), std::move(locations[1]), std::move(floors[0]), std::move(floors[1])};
}

auto readNative(const std::filesystem::path& path)
{
    constexpr auto MaxFileSize = 0xffffff;
    const auto size = std::filesystem::file_size(path);
    if (size == 0 || size > MaxFileSize) throw ForgeError(ErrorKind::Operation, "Invalid native region import size");
    std::vector<std::uint8_t> result(size);
    std::ifstream input(path, std::ios::binary);
    if (!input.read(reinterpret_cast<char*>(result.data()), result.size()) || input.peek() != EOF) {
        throw ForgeError(ErrorKind::Operation, "Native region import changed or could not be read");
    }
    return result;
}

} // namespace

std::vector<RegionId> regionsInArea(const WorldArea& area)
{
    checkArea(area);
    std::vector<RegionId> result;
    for (int x = area.x / 64; x <= (area.x + area.width - 1) / 64; ++x) {
        for (int y = area.y / 64; y <= (area.y + area.height - 1) / 64; ++y) {
            result.push_back(*World::regionId({x, y}));
        }
    }
    return result;
}

void appendLocationAnchors(std::vector<PlacementId>& result, const WorldSession& session,
                           RegionId region, const WorldArea& area, std::optional<std::uint16_t> definition) {
    const auto& locations = session.spawns(region);
    for (std::size_t i = 0; i < locations.size(); ++i) {
        const auto value = *session.placementAt(region, i);
        if (includes(area, WorldSession::anchor(value)) && (!definition || value.spawn.definitionId == *definition))
            result.push_back(value.id);
    }
}

struct WorldSession::Checkpoint {
    PlacementIdentities identities;
    decltype(editedSpawns_) spawns;
    decltype(changed_) changed;
    PlacementGroups groups;
    decltype(baselines_) baselines;
    decltype(newRegions_) created;
    decltype(selections_) selections;
    std::unique_ptr<TerrainEditing> terrain;
    std::uint64_t nextId;
    std::uint64_t nextGroupId;
};

struct WorldSession::CompositeEdit {
    std::shared_ptr<Checkpoint> before;
    std::shared_ptr<Checkpoint> after;
};

std::shared_ptr<WorldSession::Checkpoint> WorldSession::checkpoint() const
{
    return std::make_shared<Checkpoint>(Checkpoint{identities_, editedSpawns_, changed_, groups_, baselines_,
        newRegions_, selections_, terrainAuthoring_->clone({}), nextId_, nextGroupId_});
}

void WorldSession::restore(const Checkpoint& state)
{
    identities_ = state.identities;
    editedSpawns_ = state.spawns;
    changed_ = state.changed;
    groups_ = state.groups;
    baselines_ = state.baselines;
    newRegions_ = state.created;
    selections_ = state.selections;
    ownedTerrain_ = state.terrain->clone([this](auto id) { return base(id); });
    terrainAuthoring_ = ownedTerrain_.get();
    nextId_ = state.nextId;
    nextGroupId_ = state.nextGroupId;
}

WorldSession::WorldSession(const cache::Cache& cache, const assets::region::RegionStore& regions,
                           const location::LocationStore& definitions)
    : WorldSession(regions, definitions)
{
    definitionTables_ = definitionTables(cache);
}

void WorldSession::open(WorldTarget target)
{
    if (opened_ || !history_.empty()) throw ForgeError(ErrorKind::Target, "World session already has a draft");
    auto ordered = target.regions;
    std::ranges::sort(ordered);
    if (std::ranges::adjacent_find(ordered) != ordered.end() || ordered.size() > 64) {
        throw ForgeError(ErrorKind::Target, "World target contains duplicate or too many regions");
    }
    target_ = std::move(target);
    for (auto id : target_.regions) base(id);
    opened_ = checkpoint();
}

NativeRegion WorldSession::sourceRegion(RegionId id) const
{
    auto source = *requireTerrain(id);
    source.locations = spawns(id);
    return source;
}

std::set<RegionId> WorldSession::previewRegionIds() const
{
    std::set<RegionId> ids(target_.regions.begin(), target_.regions.end());
    for (const auto edited : editedRegionIds()) {
        const auto [x,y] = World::regionCoordFromId(edited);
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dy = -1; dy <= 1; ++dy) {
                if (const auto id = World::regionId({x + dx, y + dy})) ids.insert(*id);
            }
        }
    }
    return ids;
}

World WorldSession::preview() const
{
    World result;
    for (const auto id : previewRegionIds()) {
        if (terrainSnapshot(id)) result.insertRegion(buildRegion(id, spawnSource()));
    }
    return result;
}

void WorldSession::replayComposite(const CompositeEdit& edit, bool reverse, const World& current,
                                   std::span<const world::TilePosition> protectedTiles, const Publish& publish)
{
    const auto original = checkpoint();
    try {
        restore(reverse ? *edit.before : *edit.after);
        AuthoringRegionUpdate update;
        for (auto id : current.loadedRegionIds()) {
            if (terrainSnapshot(id)) {
                update.regions.push_back(buildRegion(id, spawnSource()));
                update.terrain.insert(id);
                update.scenery.insert(id);
            }
        }
        for (const auto& tile : protectedTiles) {
            const auto id = World::regionId(World::regionCoordAt(tile));
            if (id && (!terrainSnapshot(*id) || buildRegion(*id, spawnSource()).collision.blocked(tile))) {
                throw ForgeError(ErrorKind::Operation, "History would block or remove a protected footing");
            }
        }
        if (publish) publish(std::move(update));
    } catch (...) {
        restore(*original);
        throw;
    }
}

void WorldSession::requireRecipeTarget(const CommandSequence& sequence)
{
    const auto* target = std::get_if<WorldTarget>(&sequence.target);
    if (!target) throw ForgeError(ErrorKind::Target, "World session requires a world recipe");
    if (!opened_) open(*target);
    if (*target != target_) throw ForgeError(ErrorKind::Target, "Recipe targets a different set of regions");
}

void WorldSession::execute(const CommandSequence& sequence, const floor::FloorStore* floors,
                           std::span<const world::TilePosition> protectedTiles)
{
    requireRecipeTarget(sequence);
    if (sequence.commands.empty()) return;
    auto world = preview();
    executeInWorld(sequence, world, floors, protectedTiles, false);
}

std::set<RegionId> WorldSession::execute(const CommandSequence& sequence, World& world, const floor::FloorStore* floors,
                                         std::span<const world::TilePosition> protectedTiles)
{
    requireRecipeTarget(sequence);
    return executeInWorld(sequence, world, floors, protectedTiles, true);
}

std::set<RegionId> WorldSession::executeInWorld(const CommandSequence& sequence, World& world,
    const floor::FloorStore* floors, std::span<const world::TilePosition> protectedTiles, bool extendPreview)
{
    std::set<RegionId> changed;
    if (sequence.commands.empty()) return changed;

    const auto initial = checkpoint();
    const auto initialGeneration = generation_;

    if (executingBatch_) {
        throw ForgeError(ErrorKind::Operation,
            "Nested world command batch");
    }

    executingBatch_ = true;

    try {
        for (const auto& item : sequence.commands) {
            const auto* command = std::get_if<WorldCommand>(&item);
            if (!command) throw ForgeError(ErrorKind::Recipe, "World recipe contains a command for another asset family");
            run(*command, world, floors, protectedTiles, changed);
        }
        // Expand the constructed context where recent edits touch a new seam.
        if (extendPreview) {
            const auto visible = previewRegionIds();
            for (const auto id : world.loadedRegionIds()) {
                if (!visible.contains(id)) {
                    world.unloadRegion(id);
                    changed.insert(id);
                }
            }
            for (const auto id : visible) {
                if (!world.loaded(id) && terrainSnapshot(id)) {
                    world.insertRegion(buildRegion(id, spawnSource()));
                    changed.insert(id);
                }
            }
        }
        auto final = checkpoint();
        auto record = std::make_shared<CompositeEdit>(CompositeEdit{initial, std::move(final)});
        history_.reserve(cursor_ + 1);
        history_.resize(cursor_);
        history_.push_back(std::move(record));
        ++cursor_;
        generation_ = initialGeneration + 1;
        executingBatch_ = false;
        return changed;
    } catch (...) {
        executingBatch_ = false;
        generation_ = initialGeneration;
        restore(*initial);
        if (extendPreview) world = preview();
        try {
            throw;
        } catch (const ForgeError&) {
            throw;
        } catch (const std::exception& error) {
            throw ForgeError(ErrorKind::Operation, error.what());
        }
    }
}

Validation WorldSession::validate() const
{
    Validation result;
    try {
        for (const auto& draft : drafts()) {
            const auto encoded = assets::region::RegionEncoder{}.encode(draft.region);
            if (assets::region::RegionDecoder{}.decode(draft.region.id, encoded.terrain, encoded.locations) != draft.region) {
                throw ForgeError(ErrorKind::Compilation, "Native region did not survive encoding");
            }
        }
    } catch (const std::exception& error) {
        result.errors.push_back({ErrorKind::Compilation, error.what()});
    }
    return result;
}

void WorldSession::writePreview(const cache::Cache& destination) const {
    destination.requireStagedWrite();
    assets::region::RegionStore regions(destination);
    writeDraft(regions);
}

std::vector<RegionId> WorldSession::writeDraft(assets::region::RegionStore& destination) const
{
    if (const auto report = validate(); !report.valid()) {
        throw ForgeError(report.errors.front().kind, report.errors.front().message);
    }
    const auto changes = drafts();
    std::vector<assets::region::RegionEdit> edits;
    std::vector<RegionId> ids;
    for (const auto& draft : changes) {
        edits.push_back({draft.region, draft.base});
        ids.push_back(draft.region.id);
    }
    if (edits.empty()) return ids;
    try {
        destination.publish(edits, dependencies(), absentDependencies(), [&](const auto& staged) {
            if (definitionTables_ && *definitionTables_ != definitionTables(staged)) {
                throw ForgeError(ErrorKind::Conflict, "Floor or location definitions changed during the world session");
            }
        });
    } catch (const ForgeError&) {
        throw;
    } catch (const cache::WriteConflict& error) {
        throw ForgeError(ErrorKind::Conflict, error.what());
    } catch (const std::exception& error) {
        throw ForgeError(ErrorKind::Publication, error.what());
    }
    return ids;
}

PlaytestSnapshot::PlaytestSnapshot(
    const std::filesystem::path& source,
    const WorldSession& session)
{
    namespace fs = std::filesystem;

    auto pattern = (
        fs::temp_directory_path() /
        "eldoria-playtest-XXXXXX").string();

    if (!::mkdtemp(pattern.data())) {
        throw std::system_error(
            errno, std::generic_category(),
            "Create playtest directory");
    }

    root_ = pattern;

    try {
        cache_ = root_ / "cache";
        fs::create_directory(cache_);

        sourceFingerprint_ = cacheFingerprint(source);

        eld::cache::NativeLayout::copyFiles(source, cache_, fs::perms::owner_write);

        if (cacheFingerprint(cache_) != sourceFingerprint_ ||
            cacheFingerprint(source) != sourceFingerprint_) {
            throw std::runtime_error(
                "Source cache changed during playtest preparation");
        }

        std::ofstream marker(cache_ / ".asset-pipeline-copy");
        marker.exceptions(std::ios::failbit | std::ios::badbit);
        marker.close();

        {
            const eld::cache::Cache candidate(cache_);
            assets::region::RegionStore destination(candidate);

            regions_ = session.writeDraft(destination);
        }

        // Independently reopen the completed snapshot.
        const eld::cache::Cache cold(cache_);
        const assets::region::RegionStore reopened(cold);

        for (const auto& draft : session.drafts()) {
            if (*reopened.read(draft.region.id) != draft.region) {
                throw std::runtime_error(
                    "Playtest native region readback differs");
            }
        }

        const auto preview = session.preview();
        const location::LocationStore definitions(cold);
        const world::RegionLoader loader(reopened, definitions);

        for (const auto id : preview.loadedRegionIds()) {
            const auto loaded = loader.load(*reopened.read(id));

            if (loaded.collision != preview.region(id)->collision) {
                throw std::runtime_error(
                    "Playtest collision readback differs in region " +
                    std::to_string(id));
            }
        }

        fingerprint_ = cacheFingerprint(cache_);

        if (cacheFingerprint(source) != sourceFingerprint_) {
            throw std::runtime_error(
                "Source cache changed during playtest preparation");
        }

        std::cout << "Playtest snapshot: " << cache_
                  << " | changed regions: " << regions_.size()
                  << std::endl;
    } catch (...) {
        std::error_code error;
        fs::remove_all(root_, error);
        throw;
    }
}

PlaytestSnapshot::~PlaytestSnapshot() noexcept
{
    std::error_code error;
    std::filesystem::remove_all(root_, error);

    if (error) {
        std::cerr << "Playtest cleanup failed: "
                  << root_ << ": " << error.message()
                  << std::endl;
    }
}

std::vector<RegionId> WorldSession::commit(assets::region::RegionStore& destination)
{
    if (destination.isStagedCandidate()) {
        throw ForgeError(ErrorKind::Publication, "A staged world must be published by its outer plan");
    }
    const auto ids = writeDraft(destination);
    if (ids.empty()) return ids;
    baselines_.clear();
    for (auto id : target_.regions) baselines_.emplace(id, destination.find(id));
    for (auto id : ids) baselines_.insert_or_assign(id, destination.read(id));
    newRegions_.clear();
    editedSpawns_.clear();
    changed_.clear();
    history_.clear();
    cursor_ = 0;
    ownedTerrain_ = makeTerrainEditing(maps_, definitions_, [this](auto id) { return base(id); });
    terrainAuthoring_ = ownedTerrain_.get();
    opened_ = checkpoint();
    ++generation_;
    return ids;
}

void WorldSession::revert()
{
    if (!opened_) return;
    restore(*opened_);
    history_.clear();
    cursor_ = 0;
    ++generation_;
}

assets::region::RegionPayloads WorldSession::exportRegion(RegionId id) const
{
    return assets::region::RegionEncoder{}.encode(sourceRegion(id));
}

void WorldSession::run(const WorldCommand& command, World& world, const floor::FloorStore* floors,
                       std::span<const world::TilePosition> protectedTiles, std::set<RegionId>& changed)
{
    const Publish publish = [&](AuthoringRegionUpdate updated) {
        for (auto& region : updated.regions) {
            changed.insert(region.id);
            world.insertRegion(std::move(region));
        }
    };
    const auto selection = [&](const auto& name) -> const Selection& {
        const auto found = selections_.find(name);
        if (found == selections_.end()) throw ForgeError(ErrorKind::Selection, "Unknown world selection " + name);
        return found->second;
    };
    const auto samples = [&](const WorldSamples& source) {
        if (const auto* area = std::get_if<WorldArea>(&source)) return samplesIn(*area);
        const auto& result = selection(std::get<std::string>(source)).samples;
        if (result.empty()) throw ForgeError(ErrorKind::Selection, "Selection does not contain terrain samples");
        return result;
    };
    const auto verifyTarget = [&](RegionId id) {
        if (std::ranges::find(target_.regions, id) == target_.regions.end()) {
            throw ForgeError(ErrorKind::Target, "Recipe must declare region " + std::to_string(id));
        }
    };
    const auto place = [&](const PlaceLocation& item) {
        if (item.rotation > 3 || item.shape > 63) throw ForgeError(ErrorKind::Operation, "Invalid placement shape or rotation");
        verifyTarget(owner(item.anchor));
        auto placement = create(item.definition, item.shape, item.anchor);
        placement.spawn.rotation = item.rotation;
        apply({std::nullopt, placement}, world, protectedTiles, publish);
    };
    std::optional<std::size_t> floorCount;
    const auto verifyFloor = [&](std::uint8_t rawId) {
        if (!rawId) return;
        if (!floors) throw ForgeError(ErrorKind::Target, "Floor validation requires a FloorStore");
        if (!floorCount) floorCount = floors->count();
        if (rawId > *floorCount) {
            throw ForgeError(ErrorKind::Target, "Region references missing floor ID " +
                             std::to_string(static_cast<unsigned>(rawId) - 1));
        }
    };
    const auto elevation = [&](TerrainLayerPosition point) {
        const auto id = owner(point);
        verifyTarget(id);
        return -requireTerrain(id)->tile(point.sourcePlane,{point.x%64,point.y%64}).height/8;
    };
    const auto useStroke = [&](TerrainStroke stroke) {
        stroke.generation = generation_;
        for (const auto& height : stroke.heights) verifyTarget(owner(height.position));
        for (const auto& surface : stroke.surfaces) verifyTarget(owner(surface.position));
        auto change = previewTerrain(stroke,world,protectedTiles);
        for (const auto id : change.dependencies.nativeRegions) verifyTarget(id);
        for (const auto& issue : change.findings) {
            if (issue.kind == TerrainFinding::Kind::Error) {
                throw ForgeError(ErrorKind::Operation,issue.message+" at "+std::to_string(issue.position.x)+","+
                    std::to_string(issue.position.y)+","+std::to_string(issue.position.sourcePlane));
            }
        }
        applyTerrain(std::move(change),world,protectedTiles,publish);
    };
    const auto floorId = [&](std::optional<std::uint16_t> id, unsigned maximum) -> std::optional<std::uint8_t> {
        if (!id) return {};
        if (*id>=maximum) throw ForgeError(ErrorKind::Target,"Floor ID "+std::to_string(*id)+" exceeds the native layer range");
        const auto raw = static_cast<std::uint8_t>(*id+1);
        verifyFloor(raw);
        return raw;
    };
    const auto applyPlacements = [&](PlacementEdit edit, const std::string& name) {
        Selection selection;
        if (!name.empty()) {
            for (const auto& change : edit.placements) if (change.after) selection.placements.push_back(change.after->id);
        }
        applyEdit(std::move(edit),world,protectedTiles,publish);
        if (!name.empty()) selections_.insert_or_assign(name,std::move(selection));
    };
    const auto add = [&](NativeRegion region) {
        const auto id = region.id;
        verifyTarget(id);
        if (hasRegion(id)) throw ForgeError(ErrorKind::Conflict, "Region already exists");
        for (const auto& tile : region.tiles) {
            verifyFloor(tile.underlay);
            verifyFloor(tile.overlay);
        }
        for (const auto& placement : region.locations) {
            if (!definitions_.contains(placement.definitionId)) {
                throw ForgeError(ErrorKind::Target, "Region references missing location ID " +
                                 std::to_string(placement.definitionId));
            }
        }
        assets::region::RegionEncoder{}.encode(region);
        newRegions_.emplace(id, std::make_shared<const NativeRegion>(std::move(region)));
        world = preview();
        for (const auto id : world.loadedRegionIds()) changed.insert(id);
    };

    std::visit([&](const auto& item) {
        using Type = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<Type, SelectWorld>) {
            if (item.name.empty()) throw ForgeError(ErrorKind::Selection, "Selection needs a name");
            if (!item.placementIds.empty()) {
                if (item.kind != WorldSelectionKind::Locations) {
                    throw ForgeError(ErrorKind::Selection, "Only location selections accept placement IDs");
                }
                Selection result;
                std::set<PlacementId> unique;
                for (const auto id : item.placementIds) {
                    const auto placement = find(PlacementId{id});
                    if (!placement || !unique.insert(placement->id).second) {
                        throw ForgeError(ErrorKind::Selection, "Invalid or duplicate placement identity");
                    }
                    verifyTarget(placement->region);
                    result.placements.push_back(placement->id);
                }
                selections_.insert_or_assign(item.name, std::move(result));
                return;
            }
            auto area = item.area;
            if (item.kind == WorldSelectionKind::Region) {
                if (!item.region) throw ForgeError(ErrorKind::Selection, "Region selection requires an ID");
                area = {(*item.region >> 8) * 64, (*item.region & 255) * 64, 64, 64, item.area.plane};
            }
            Selection result;
            for (const auto id : regionsInArea(area)) {
                verifyTarget(id);
                if (!hasRegion(id)) throw ForgeError(ErrorKind::Selection, "Selection intersects an absent region");
                if (item.kind != WorldSelectionKind::Locations) continue;
                appendLocationAnchors(result.placements, *this, id, area, item.definition);
            }
            if (item.kind != WorldSelectionKind::Locations) result.samples = samplesIn(area);
            selections_.insert_or_assign(item.name, std::move(result));
        } else if constexpr (std::is_same_v<Type, SculptTerrain>) {
            const auto operation = item.brush.operation;

            if (operation != TerrainBrushOperation::Raise &&
                operation != TerrainBrushOperation::Lower &&
                operation != TerrainBrushOperation::Flatten &&
                operation != TerrainBrushOperation::Smooth) {
                throw ForgeError(ErrorKind::Operation,
                    "Unsupported sculpting operation");
            }

            if (item.sourcePlane < 0 || item.sourcePlane >= 4 ||
                item.dabs.empty() || item.dabs.size() > 4096 ||
                !std::isfinite(item.brush.radius) ||
                item.brush.radius <= 0 || item.brush.radius > 64 ||
                !std::isfinite(item.brush.strength)) {
                throw ForgeError(ErrorKind::Operation,
                    "Invalid terrain stroke");
            }

            for (const auto& dab : item.dabs) {
                if (!std::isfinite(dab.x) ||
                    !std::isfinite(dab.y) ||
                    dab.x < 0 || dab.x >= NativeSize ||
                    dab.y < 0 || dab.y >= NativeSize) {
                    throw ForgeError(ErrorKind::Operation,
                        "Terrain dab outside native world");
                }
            }

            TerrainStroke stroke;
            stroke.sourcePlane = item.sourcePlane;
            stroke.brush = item.brush;
            stroke.dabs = item.dabs;

            useStroke(std::move(stroke));

        } else if constexpr (std::is_same_v<Type, EditElevation>) {
            TerrainStroke stroke;
            stroke.brush.operation = item.operation;
            stroke.brush.strength = item.strength;
            stroke.brush.flattenTicks = item.heightTicks;
            stroke.brush.seed = item.seed;
            stroke.brush.talusTicks = item.talusTicks;
            stroke.brush.radius = item.radius;
            stroke.brush.falloff = item.falloff;
            if (item.iterations < 1 || item.iterations > 16 || item.talusTicks < 0 || item.talusTicks > 255 ||
                item.operation == TerrainBrushOperation::Paint || item.operation == TerrainBrushOperation::SetSolid) {
                throw ForgeError(ErrorKind::Operation, "Invalid terrain operation or iteration settings");
            }
            if (item.center) {
                const auto* area = std::get_if<WorldArea>(&item.samples);
                if (!area || !std::isfinite(item.center->x) || !std::isfinite(item.center->y) ||
                    !std::isfinite(item.radius) || item.radius <= 0 || item.radius > 64 ||
                    item.center->x < 0 || item.center->x >= NativeSize || item.center->y < 0 || item.center->y >= NativeSize) {
                    throw ForgeError(ErrorKind::Operation, "Brush needs a valid center, radius and source plane");
                }
                stroke.sourcePlane = area->plane;
                stroke.dabs.push_back(*item.center);
            } else {
                stroke.samples = samples(item.samples);
                stroke.sourcePlane = stroke.samples.front().sourcePlane;
                for (const auto& point : stroke.samples) verifyTarget(owner(point));
            }
            for (int iteration = 0; iteration < item.iterations; ++iteration) {
                stroke.generation = generation_;
                auto candidate = previewTerrain(stroke, world, protectedTiles);
                for (const auto id : candidate.dependencies.nativeRegions) verifyTarget(id);
                applyTerrain(std::move(candidate), world, protectedTiles, publish);
            }
        } else if constexpr (std::is_same_v<Type, EditSurface>) {
            TerrainPreview change;
            change.generation = generation_;
            change.edit.allowNativeFields = true;
            for (const auto& point : samples(item.samples)) {
                const auto id = owner(point);
                verifyTarget(id);
                const auto previous = cell(requireTerrain(id)->tile(point.sourcePlane, {point.x % 64, point.y % 64}));
                auto next = previous;
                switch (item.operation) {
                case SurfaceOperation::PaintUnderlay:
                case SurfaceOperation::PaintOverlay: {
                    const bool underlay = item.operation == SurfaceOperation::PaintUnderlay;
                    if (!floors || item.value < 0 || item.value >= (underlay ? 174 : 255) ||
                        !floors->contains(static_cast<std::uint16_t>(item.value))) {
                        throw ForgeError(ErrorKind::Operation, "Unknown or unrepresentable floor definition");
                    }
                    (underlay ? next.underlay : next.overlay) = static_cast<std::uint8_t>(item.value + 1);
                    break;
                }
                case SurfaceOperation::ClearSurface:
                    if (item.value < 0 || item.value > 2) throw ForgeError(ErrorKind::Operation, "Invalid surface layer");
                    if (item.value != 2) next.underlay = 0;
                    if (item.value != 1) next.overlay = 0;
                    break;
                case SurfaceOperation::SetShape:
                    if (item.value < 0 || item.value > 11) throw ForgeError(ErrorKind::Operation, "Invalid overlay shape");
                    next.shape = static_cast<std::uint8_t>(item.value);
                    break;
                case SurfaceOperation::RotateSurface:
                    if (item.value < 0 || item.value > 3) throw ForgeError(ErrorKind::Operation, "Invalid surface rotation");
                    next.turn = static_cast<world::QuarterTurn>((world::quarterTurns(previous.turn) + item.value) % 4);
                    break;
                case SurfaceOperation::SetFlags:
                    if (item.value < 0 || item.value > 32) throw ForgeError(ErrorKind::Operation, "Invalid native tile flags");
                    next.settings = static_cast<std::uint8_t>(item.value);
                    break;
                }
                if (next != previous) change.edit.cells.push_back({point, previous, next});
            }
            applyTerrain(std::move(change), world, protectedTiles, publish);
        } else if constexpr (std::is_same_v<Type, PlaceLocation>) {
            place(item);
        } else if constexpr (std::is_same_v<Type, EditPlacements>) {
            const auto selected = selection(item.selection).placements;
            if (selected.empty()) throw ForgeError(ErrorKind::Selection, "Selection contains no placements");
            PlacementEdit edit;
            switch (item.operation) {
            case PlacementOperation::Remove:
                for (auto id : selected) {
                    const auto placement = find(id);
                    if (!placement) throw ForgeError(ErrorKind::Selection, "Selection refers to a removed placement");
                    edit.placements.push_back({placement, std::nullopt});
                }
                break;
            case PlacementOperation::Group:
                owner(item.origin);
                edit.groups.push_back({std::nullopt, makeGroup(item.group, item.origin, selected)});
                break;
            case PlacementOperation::Ungroup: {
                std::set<PlacementGroupId> removed;
                for (auto id : selected) {
                    if (const auto* group = groupFor(id); group && removed.insert(group->id).second) {
                        edit.groups.push_back({*group, std::nullopt});
                    }
                }
                break;
            }
            default:
                owner(item.origin);
                owner(item.destination);
                if (item.turns < 0 || item.turns > 3) throw ForgeError(ErrorKind::Operation, "Invalid placement rotation");
                edit = transform(selected, item.origin, item.destination, item.turns,
                                 item.operation == PlacementOperation::Duplicate);
                break;
            }
            for (const auto& change : edit.placements) {
                if (change.before) verifyTarget(change.before->region);
                if (change.after) verifyTarget(change.after->region);
            }
            applyEdit(std::move(edit), world, protectedTiles, publish);
        } else if constexpr (std::is_same_v<Type, TerrainProfile>) {
            const eld::diagnostics::Scope timing(eld::diagnostics::Stage::Procedural);
            useStroke(profileStroke(item,elevation));
        } else if constexpr (std::is_same_v<Type, GradeCorridor>) {
            const eld::diagnostics::Scope timing(eld::diagnostics::Stage::Procedural);
            for (auto id : regionsInArea(item.area)) verifyTarget(id);
            TerrainPaint paint{floorId(item.underlay,174),floorId(item.overlay,255)};
            if (item.contour) {
                auto plan = planContour(item,*this);
                if (plan.stroke.surfaces.empty())
                    throw ForgeError(ErrorKind::Operation,"No paintable contour tiles. Check the area, width and preserved overlays.");
                useStroke(std::move(plan.stroke));
                return;
            }
            // The original corridor paints a full overlay inside its core.
            if (item.overlay) {
                paint.shape = 0;
                paint.turn = world::QuarterTurn::Zero;
            }
            useStroke(corridorStroke(item,paint,elevation));
        } else if constexpr (std::is_same_v<Type, StampHeightmap>) {
            const eld::diagnostics::Scope timing(eld::diagnostics::Stage::Procedural);
            for (auto id : regionsInArea(item.area)) verifyTarget(id);
            useStroke(heightmapStroke(item));
        } else if constexpr (std::is_same_v<Type, SelectLayoutMask>) {
            const eld::diagnostics::Scope timing(eld::diagnostics::Stage::Procedural);
            Selection result;
            result.samples = selectLayout(item);
            for (const auto& point : result.samples) {
                verifyTarget(owner(point));
                requireTerrain(owner(point));
            }
            selections_.insert_or_assign(item.name,std::move(result));
        } else if constexpr (std::is_same_v<Type, PlaceAssembly>) {
            const eld::diagnostics::Scope timing(eld::diagnostics::Stage::Procedural);
            applyPlacements(planAssembly(item,*this,world,definitions_,protectedTiles),item.saveAs);
        } else if constexpr (std::is_same_v<Type, ReplaceLocations>) {
            const eld::diagnostics::Scope timing(eld::diagnostics::Stage::Procedural);
            applyPlacements(replaceLocations(selection(item.selection).placements,item.definition,*this,definitions_),{});
        } else if constexpr (std::is_same_v<Type, ScatterLocations>) {
            const eld::diagnostics::Scope timing(eld::diagnostics::Stage::Procedural);
            if (item.constraints) {
                for (const auto id : regionsInArea(item.area)) {
                    verifyTarget(id);
                    if (!hasRegion(id)) throw ForgeError(ErrorKind::Target,"Scatter area intersects absent region "+std::to_string(id));
                }
                floorId(item.constraints->underlay,174);
                floorId(item.constraints->overlay,255);
                applyPlacements(planScatter(item,*this,world,definitions_,protectedTiles),item.constraints->saveAs);
                return;
            }
            if (item.definitions.empty() || !item.spacing || item.spacing > 64 || item.count > 4096 || item.shape > 63) {
                throw ForgeError(ErrorKind::Operation, "Invalid scatter definition list, spacing, count or shape");
            }
            auto points = samplesIn(item.area);
            auto random = item.seed;
            for (std::size_t i = points.size(); i > 1; --i) {
                random = random * 1664525u + 1013904223u;
                std::swap(points[i - 1], points[random % i]);
            }
            std::vector<TerrainLayerPosition> used;
            for (auto id : regionsInArea(item.area)) {
                verifyTarget(id);
                for (std::size_t i = 0; i < spawns(id).size(); ++i) {
                    const auto point = anchor(*placementAt(id, i));
                    if (point.sourcePlane == item.area.plane) used.push_back(point);
                }
            }
            unsigned placed = 0;
            for (const auto& point : points) {
                if (placed == item.count) break;
                if (std::ranges::any_of(used, [&](auto other) {
                    return std::max(std::abs(point.x - other.x), std::abs(point.y - other.y)) < static_cast<int>(item.spacing);
                })) continue;
                random = random * 1664525u + 1013904223u;
                place({item.definitions[random % item.definitions.size()], point, item.shape, std::uint8_t(random >> 30)});
                used.push_back(point);
                ++placed;
            }
            if (placed != item.count) throw ForgeError(ErrorKind::Operation, "Scatter cannot satisfy the requested spacing");
        } else if constexpr (std::is_same_v<Type, CopyPlane>) {
            verifyTarget(item.region);
            if (item.source < 0 || item.source >= 4 || item.destination < 0 || item.destination >= 4) {
                throw ForgeError(ErrorKind::Operation, "Invalid source or destination plane");
            }
            const auto data = requireTerrain(item.region);
            TerrainPreview change;
            change.generation = generation_;
            change.edit.allowNativeFields = true;
            for (int x = 0; x < 64; ++x) {
                for (int y = 0; y < 64; ++y) {
                    const auto& from = data->tile(item.source, {x, y});
                    const auto& to = data->tile(item.destination, {x, y});
                    if (from.underlay != to.underlay) verifyFloor(from.underlay);
                    if (from.overlay != to.overlay) verifyFloor(from.overlay);
                    const TerrainLayerPosition at{(item.region >> 8) * 64 + x, (item.region & 255) * 64 + y,
                                                   item.destination};
                    if (from.height != to.height) change.edit.corners.push_back({at, -to.height / 8, -from.height / 8});
                    if (cell(from) != cell(to)) change.edit.cells.push_back({at, cell(to), cell(from)});
                }
            }
            applyTerrain(std::move(change), world, protectedTiles, publish);
        } else if constexpr (std::is_same_v<Type, CreateRegion>) {
            static constexpr std::array<std::uint8_t, NativeRegion::TileCount> terrain{};
            constexpr std::array<std::uint8_t, 1> empty{0};
            add(assets::region::RegionDecoder{}.decode(item.id, terrain, empty));
        } else if constexpr (std::is_same_v<Type, CopyRegion>) {
            auto source = sourceRegion(item.source);
            source.id = item.id;
            add(std::move(source));
        } else if constexpr (std::is_same_v<Type, ImportRegion>) {
            if (item.staged) {
                if (!item.selfContained()) throw ForgeError(ErrorKind::Recipe, "Invalid staged region input pair");
                add(assets::region::RegionDecoder{}.decode(item.id, item.staged->terrain.bytes,
                                                         item.staged->locations.bytes));
            } else {
                add(assets::region::RegionDecoder{}.decode(item.id, readNative(item.terrain), readNative(item.locations)));
            }
        }
    }, command);
}

}
