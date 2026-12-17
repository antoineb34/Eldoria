#include "world/WorldSession.h"

#include "world/collision/CollisionBuilder.h"
#include "world/location/LocationLoader.h"
#include "world/procedural/LayoutGeometry.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <tuple>

namespace eld::forge {
namespace {
using eld::world::TilePosition;
using eld::world::World;

PlacementId importedId(std::uint16_t region, std::size_t index)
{
    return PlacementId{(static_cast<std::uint64_t>(region) << 32) + index + 1};
}

auto spawnKey(const eld::assets::region::Region::Location& spawn)
{
    return std::tuple{spawn.definitionId, spawn.level, spawn.position.x, spawn.position.y};
}

std::uint16_t owningRegion(TilePosition tile)
{
    const auto region = World::regionId(World::regionCoordAt(tile));
    if (!region) {
        throw std::invalid_argument("Tile is outside the native map");
    }
    return *region;
}

using LayerPosition = eld::world::TerrainLayerPosition;

void validatePivot(LayerPosition pivot)
{
    if (!World::regionId(World::regionCoordAt({pivot.x, pivot.y, 0})) ||
        pivot.sourcePlane < 0 || pivot.sourcePlane >= static_cast<int>(eld::assets::region::Region::LevelCount)) {
        throw std::invalid_argument("The group pivot is outside the native map");
    }
}

template<class ContainsPlacement>
void validateGroups(const PlacementGroups& groups, ContainsPlacement contains)
{
    std::set<PlacementId> members;
    for (const auto& [id, group] : groups) {
        validatePivot(group.pivot);
        if (id != group.id || id == PlacementGroupId{} || group.members.size() < 2 ||
            group.name.empty() || group.name.size() > 64 || group.name.find_first_of("\r\n") != std::string::npos) {
            throw std::invalid_argument("Invalid placement group");
        }
        for (const auto member : group.members) {
            if (!contains(member) || !members.insert(member).second) {
                throw std::invalid_argument("A group has a missing member or a member belongs to two groups");
            }
        }
    }
}

} // namespace

WorldSession::WorldSession(const eld::assets::region::RegionStore& maps,
                                 const eld::location::LocationStore& definitions,
                                 PlacementIdentities identities, std::uint64_t nextId,
                                 PlacementGroups groups, std::uint64_t nextGroupId,
                                 TerrainEditing* terrainAuthoring)
    : maps_(maps), definitions_(definitions), identities_(std::move(identities)),
      groups_(std::move(groups)), nextGroupId_(nextGroupId),
      terrainAuthoring_(terrainAuthoring), nextId_(nextId), loader_(maps, definitions)
{
    if (!terrainAuthoring_) {
        ownedTerrain_ = makeTerrainEditing(maps_, definitions_, [this](auto id) { return base(id); });
        terrainAuthoring_ = ownedTerrain_.get();
    }
    if (nextId_ < FirstNewId) {
        throw std::invalid_argument("Invalid next placement identity");
    }
    std::set<PlacementId> used;
    for (const auto& [region, ids] : identities_) {
        if (!base(region) || base(region)->locations.size() != ids.size()) {
            throw std::runtime_error("Placement identity count differs from native region " + std::to_string(region));
        }
        for (const auto id : ids) {
            const auto value = static_cast<std::uint64_t>(id);
            const auto originalRegion = static_cast<std::uint16_t>(value >> 32);
            if (value == 0 || value >= nextId_ || !used.insert(id).second ||
                (value < FirstNewId && originalRegion != region && !identities_.contains(originalRegion))) {
                throw std::runtime_error("Invalid or duplicate placement identity");
            }
        }
    }
    if (nextGroupId_ == 0 || (!groups_.empty() && static_cast<std::uint64_t>(groups_.rbegin()->first) >= nextGroupId_)) {
        throw std::invalid_argument("Invalid next group identity");
    }
    validateGroups(groups_, [&](PlacementId id) { return find(id).has_value(); });
}

const std::vector<eld::assets::region::Region::Location>& WorldSession::spawns(std::uint16_t region) const
{
    const auto edited = editedSpawns_.find(region);
    if (edited != editedSpawns_.end()) return edited->second;
    const auto source = base(region);
    if (!source) throw std::out_of_range("Unknown region " + std::to_string(region));
    return source->locations;
}

std::optional<Placement> WorldSession::placementAt(std::uint16_t region, std::size_t index) const
{
    const auto& records = spawns(region);
    if (index >= records.size()) {
        return std::nullopt;
    }
    const auto ids = identities_.find(region);
    const auto id = ids == identities_.end() ? importedId(region, index) : ids->second.at(index);
    return Placement{id, region, records[index]};
}

std::optional<Placement> WorldSession::find(PlacementId id) const
{
    for (const auto& [region, ids] : identities_) {
        const auto found = std::ranges::find(ids, id);
        if (found != ids.end()) {
            return placementAt(region, found - ids.begin());
        }
    }
    const auto value = static_cast<std::uint64_t>(id);
    const auto region = static_cast<std::uint16_t>(value >> 32);
    const auto ordinal = static_cast<std::uint32_t>(value);
    if (value < FirstNewId && ordinal != 0 && !identities_.contains(region) && hasRegion(region)) {
        return placementAt(region, ordinal - 1);
    }
    return std::nullopt;
}

Placement WorldSession::create(std::uint16_t definition, std::uint8_t shape,
                                  eld::world::TerrainLayerPosition anchor) const
{
    return at({PlacementId{nextId_}, 0, {.definitionId = definition, .shape = shape}}, anchor);
}

Placement WorldSession::at(Placement placement, eld::world::TerrainLayerPosition anchor)
{
    if (anchor.sourcePlane < 0 || anchor.sourcePlane >= static_cast<int>(eld::assets::region::Region::LevelCount)) {
        throw std::invalid_argument("Invalid source plane");
    }
    placement.region = owningRegion({anchor.x, anchor.y, 0});
    placement.spawn.position = {anchor.x % World::RegionSize, anchor.y % World::RegionSize};
    placement.spawn.level = static_cast<std::uint8_t>(anchor.sourcePlane);
    return placement;
}

eld::world::TerrainLayerPosition WorldSession::anchor(const Placement& placement)
{
    const auto coord = World::regionCoordFromId(placement.region);
    return {World::RegionSize * coord.x + placement.spawn.position.x,
            World::RegionSize * coord.y + placement.spawn.position.y, placement.spawn.level};
}

eld::world::Location WorldSession::preview(const Placement& placement,
                                               const eld::world::Region& region) const
{
    return loader_.preview(placement.spawn, spawns(placement.region), region);
}

const PlacementGroup* WorldSession::groupFor(PlacementId id) const
{
    const auto found = std::ranges::find_if(groups_, [&](const auto& entry) {
        return std::ranges::find(entry.second.members, id) != entry.second.members.end();
    });
    return found == groups_.end() ? nullptr : &found->second;
}

PlacementGroup WorldSession::makeGroup(std::string name, LayerPosition pivot,
                                          std::vector<PlacementId> members) const
{
    return {PlacementGroupId{nextGroupId_}, std::move(name), pivot, std::move(members)};
}

PlacementEdit WorldSession::transform(std::span<const PlacementId> selection, LayerPosition origin,
                                         LayerPosition target, int turns, bool duplicate) const
{
    validatePivot(origin);
    validatePivot(target);
    turns = ((turns % 4) + 4) % 4;
    PlacementEdit edit;
    std::map<PlacementId, PlacementId> copies;
    auto nextId = nextId_;
    for (const auto id : selection) {
        const auto before = find(id);
        if (!before) {
            throw std::invalid_argument("A selected placement no longer exists");
        }
        auto after = *before;
        const auto at = anchor(*before);
        const auto definition = definitions_.find(before->spawn.definitionId);
        const auto [oldWidth, oldLength] = eld::world::LocationLoader::footprint(before->spawn, definition);
        after.spawn.rotation = static_cast<std::uint8_t>((after.spawn.rotation + turns) % 4);
        const auto [width, length] = eld::world::LocationLoader::footprint(after.spawn, definition);
        // Rotate the footprint midpoint on a doubled grid, then recover its
        // southwest anchor. This preserves rectangular and even-width pieces.
        const auto [east, north] = rotateLayoutOffset(2 * (at.x - origin.x) + oldWidth - 1,
                                               2 * (at.y - origin.y) + oldLength - 1, turns);
        // Single-placement edits keep the native anchor on the cursor.
        const int x = selection.size() == 1 ? target.x + at.x - origin.x : target.x + (east + 1 - width) / 2;
        const int y = selection.size() == 1 ? target.y + at.y - origin.y : target.y + (north + 1 - length) / 2;
        after = WorldSession::at(after, {x, y,
                                           at.sourcePlane + target.sourcePlane - origin.sourcePlane});
        const auto destination = anchor(after);
        const auto last = World::regionCoordAt({destination.x + std::max(1, width) - 1,
                                                destination.y + std::max(1, length) - 1, 0});
        const auto first = World::regionCoordFromId(after.region);
        for (int x = first.x; x <= last.x; ++x) {
            for (int y = first.y; y <= last.y; ++y) {
                const auto region = World::regionId({x, y});
                if (!region || !hasRegion(*region)) {
                    throw std::invalid_argument("A selected footprint would leave the native map");
                }
            }
        }
        if (duplicate) {
            if (nextId == std::numeric_limits<std::uint64_t>::max()) {
                throw std::invalid_argument("No placement identities remain");
            }
            after.id = PlacementId{nextId++};
            copies.emplace(id, after.id);
        }
        edit.placements.push_back({duplicate ? std::nullopt : before, after});
    }

    auto nextGroup = nextGroupId_;
    for (const auto& [id, group] : groups_) {
        if (!std::ranges::all_of(group.members, [&](PlacementId member) {
                return std::ranges::find(selection, member) != selection.end();
            })) {
            continue;
        }
        auto after = group;
        const auto [east, north] = rotateLayoutOffset(group.pivot.x - origin.x, group.pivot.y - origin.y, turns);
        after.pivot = {target.x + east, target.y + north,
                       group.pivot.sourcePlane + target.sourcePlane - origin.sourcePlane};
        if (duplicate) {
            if (nextGroup == std::numeric_limits<std::uint64_t>::max()) {
                throw std::invalid_argument("No placement group identities remain");
            }
            after.id = PlacementGroupId{nextGroup++};
            for (auto& member : after.members) {
                member = copies.at(member);
            }
        }
        edit.groups.push_back({duplicate ? std::nullopt : std::optional{group}, std::move(after)});
    }
    return edit;
}

void WorldSession::transact(const PlacementEdit& edit, const World& world,
                               std::span<const TilePosition> protectedTiles, const Publish& publish)
{
    const auto& changes = edit.placements;
    std::map<PlacementId, const PlacementChange*> byIdentity;
    for (const auto& change : changes) {
        if ((!change.before && !change.after) || (change.before && find(change.before->id) != change.before) ||
            (change.before && change.after && change.before->id != change.after->id) ||
            (!change.before && find(change.after->id))) {
            throw std::invalid_argument("A placement changed before the edit could be applied");
        }
        const auto id = change.before ? change.before->id : change.after->id;
        if (!byIdentity.emplace(id, &change).second) {
            throw std::invalid_argument("A placement can change only once in an edit");
        }
    }

    auto nextGroups = groups_;
    std::set<PlacementGroupId> groupChanges;
    for (const auto& change : edit.groups) {
        const auto id = change.before ? change.before->id : change.after->id;
        const auto current = groups_.find(id);
        if (!groupChanges.insert(id).second ||
            (change.before && (current == groups_.end() || current->second != *change.before)) ||
            (!change.before && current != groups_.end()) ||
            (change.after && change.after->id != id)) {
            throw std::invalid_argument("A placement group changed before the edit could be applied");
        }
        if (change.after) {
            nextGroups.insert_or_assign(id, *change.after);
        } else {
            nextGroups.erase(id);
        }
    }
    validateGroups(nextGroups, [&](PlacementId id) {
        const auto edit = byIdentity.find(id);
        return edit == byIdentity.end() ? find(id).has_value() : edit->second->after.has_value();
    });

    PlacementUpdate update;
    std::set<std::uint16_t> collision;
    const auto affect = [&](const Placement& placement) {
        if (!hasRegion(placement.region) || placement.spawn.level >= eld::assets::region::Region::LevelCount ||
            placement.spawn.position.x < 0 || placement.spawn.position.x >= World::RegionSize ||
            placement.spawn.position.y < 0 || placement.spawn.position.y >= World::RegionSize ||
            placement.spawn.rotation > 3 || placement.spawn.shape > 63) {
            throw std::invalid_argument("Placement is outside the native map");
        }
        update.scenery.insert(placement.region);
        collision.insert(placement.region);
        const auto* current = world.region(placement.region);
        auto offscreen = current ? std::nullopt : std::optional{buildRegion(placement.region, spawnSource())};
        const auto resolved = preview(placement, current ? *current : *offscreen);
        const auto addTile = [&](TilePosition position) {
            const auto id = World::regionId(World::regionCoordAt(position));
            if (id && hasRegion(*id)) {
                collision.insert(*id);
            }
        };
        eld::world::CollisionBuilder::visit(resolved, addTile, [&](TilePosition position, int dx, int dy) {
            addTile({position.x + dx, position.y + dy, position.plane});
        });
    };
    for (const auto& change : changes) {
        if (change.before) {
            affect(*change.before);
        }
        if (change.after) {
            if (!change.before && !definitions_.find(change.after->spawn.definitionId)) {
                throw std::invalid_argument("New placement refers to an unknown location definition");
            }
            affect(*change.after);
        }
    }

    auto nextSpawns = editedSpawns_;
    auto nextIdentities = identities_;
    auto nextChanged = changed_;
    for (const auto region : update.scenery) {
        auto& records = nextSpawns[region];
        records.clear();
        auto& ids = nextIdentities[region];
        ids.clear();
        std::vector<Placement> placements;
        for (std::size_t index = 0; index < spawns(region).size(); ++index) {
            const auto placement = *placementAt(region, index);
            const auto changed = byIdentity.find(placement.id);
            if (changed == byIdentity.end()) {
                placements.push_back(placement);
            } else if (const auto& after = changed->second->after; after && after->region == region) {
                placements.push_back(*after);
            }
        }
        for (const auto& change : changes) {
            if (change.after && change.after->region == region &&
                (!change.before || change.before->region != region)) {
                placements.push_back(*change.after);
            }
        }
        std::ranges::sort(placements, {}, [](const Placement& placement) {
            // Imported IDs preserve the original native order at equal packed positions.
            return std::tuple{spawnKey(placement.spawn), placement.id};
        });
        for (const auto& placement : placements) {
            ids.push_back(placement.id);
            records.push_back(placement.spawn);
        }
        nextChanged.insert(region);
    }

    const eld::world::SpawnSource source = [&](std::uint16_t region) -> const auto& {
        const auto edited = nextSpawns.find(region);
        return edited == nextSpawns.end() ? base(region)->locations : edited->second;
    };
    for (const auto region : collision) {
        const auto* loaded = world.region(region);
        const bool protectsTile = std::ranges::any_of(protectedTiles, [&](TilePosition tile) {
            return World::regionId(World::regionCoordAt(tile)) == region;
        });
        if (!loaded && !protectsTile) {
            continue;
        }
        auto rebuilt = buildRegion(region, source);
        for (const auto& tile : protectedTiles) {
            if (rebuilt.collision.contains(tile) && rebuilt.collision.blocked(tile)) {
                throw std::invalid_argument("Placement would block the player or playtest spawn");
            }
        }
        if (loaded) {
            update.regions.push_back(std::move(rebuilt));
        }
    }

    publish(std::move(update));
    editedSpawns_.swap(nextSpawns);
    identities_.swap(nextIdentities);
    changed_.swap(nextChanged);
    groups_.swap(nextGroups);
}

void WorldSession::apply(PlacementChange change, const World& world,
                            std::span<const TilePosition> protectedTiles, const Publish& publish)
{
    applyTogether({change}, world, protectedTiles, publish);
}

void WorldSession::applyTogether(std::vector<PlacementChange> changes, const World& world,
                                    std::span<const TilePosition> protectedTiles, const Publish& publish)
{
    applyEdit({std::move(changes), {}}, world, protectedTiles, publish);
}

void WorldSession::applyEdit(PlacementEdit edit, const World& world,
                                std::span<const TilePosition> protectedTiles, const Publish& publish)
{
    std::erase_if(edit.placements, [](const auto& change) { return change.before == change.after; });
    std::erase_if(edit.groups, [](const auto& change) { return change.before == change.after; });
    if (edit.placements.empty() && edit.groups.empty()) {
        return;
    }
    auto nextId = nextId_;
    std::set<PlacementId> removed;
    for (const auto& change : edit.placements) {
        if (!change.before) {
            if (change.after->id != PlacementId{nextId} || nextId == std::numeric_limits<std::uint64_t>::max()) {
                throw std::invalid_argument("Invalid new placement identity");
            }
            ++nextId;
        }
        if (!change.after) {
            removed.insert(change.before->id);
        }
    }

    auto nextGroupId = nextGroupId_;
    for (const auto& change : edit.groups) {
        if (!change.before) {
            if (change.after->id != PlacementGroupId{nextGroupId} ||
                nextGroupId == std::numeric_limits<std::uint64_t>::max()) {
                throw std::invalid_argument("Invalid new placement group identity");
            }
            ++nextGroupId;
        }
    }
    if (!removed.empty()) {
        for (const auto& [id, group] : groups_) {
            if (std::ranges::any_of(edit.groups, [&](const auto& change) {
                    return change.before && change.before->id == id;
                })) {
                continue;
            }
            auto remaining = group;
            if (std::erase_if(remaining.members, [&](PlacementId member) { return removed.contains(member); }) != 0) {
                edit.groups.push_back({group, remaining.members.size() >= 2
                    ? std::optional{std::move(remaining)} : std::nullopt});
            }
        }
    }

    if (executingBatch_) {
        transact(edit, world, protectedTiles, publish);
        nextId_ = nextId;
        nextGroupId_ = nextGroupId;
        ++generation_;
        return;
    }

    history_.reserve(history_.size() + 1);
    transact(edit, world, protectedTiles, publish);
    nextId_ = nextId;
    nextGroupId_ = nextGroupId;
    history_.resize(cursor_);
    history_.push_back(std::move(edit));
    ++cursor_;
    ++generation_;
}

eld::world::SpawnSource WorldSession::spawnSource() const
{
    return [this](std::uint16_t region) -> const auto& { return spawns(region); };
}

eld::world::Region WorldSession::buildRegion(std::uint16_t region, const eld::world::SpawnSource& spawns) const
{
    return loader_.load(*terrainSnapshot(region), spawns, [this](auto id) { return terrainSnapshot(id); });
}

std::shared_ptr<const assets::region::Region> WorldSession::base(assets::region::RegionId id) const
{
    if (const auto found = newRegions_.find(id); found != newRegions_.end()) return found->second;
    if (const auto found = baselines_.find(id); found != baselines_.end()) return found->second;
    auto source = maps_.find(id);
    baselines_.emplace(id, source);
    return source;
}

bool WorldSession::hasRegion(assets::region::RegionId id) const
{
    return newRegions_.contains(id) || maps_.contains(id);
}

std::shared_ptr<const assets::region::Region> WorldSession::terrainSnapshot(assets::region::RegionId id) const
{
    if (!base(id)) return {};
    return terrainAuthoring_ ? terrainAuthoring_->terrain(id) : base(id);
}

std::shared_ptr<const assets::region::Region> WorldSession::requireTerrain(assets::region::RegionId id) const
{
    const auto source = terrainSnapshot(id);
    if (!source) throw std::out_of_range("Unknown region " + std::to_string(id));
    return source;
}

std::set<assets::region::RegionId> WorldSession::editedRegionIds() const
{
    auto ids = terrainAuthoring_ ? terrainAuthoring_->editedRegions() : std::set<assets::region::RegionId>{};
    ids.insert(changed_.begin(), changed_.end());
    for (const auto& [id, unused] : newRegions_) ids.insert(id);
    std::erase_if(ids, [&](const auto id) {
        if (newRegions_.contains(id)) return false;
        const auto expected = base(id);
        return expected && expected->tiles == requireTerrain(id)->tiles && expected->locations == spawns(id);
    });
    return ids;
}

std::vector<RegionDraft> WorldSession::drafts() const
{
    std::vector<RegionDraft> result;
    for (auto id : editedRegionIds()) {
        auto authored = *requireTerrain(id);
        authored.locations = spawns(id);
        auto expected = newRegions_.contains(id) ? nullptr : base(id);
        result.push_back({std::move(expected), std::move(authored)});
    }
    return result;
}

std::vector<std::shared_ptr<const assets::region::Region>> WorldSession::dependencies() const
{
    std::vector<std::shared_ptr<const assets::region::Region>> result;
    for (const auto& [id, source] : baselines_) {
        if (source) result.push_back(source);
    }
    return result;
}

std::vector<assets::region::RegionId> WorldSession::absentDependencies() const
{
    std::vector<assets::region::RegionId> result;
    for (const auto& [id, source] : baselines_) {
        if (!source && !newRegions_.contains(id)) result.push_back(id);
    }
    return result;
}

std::map<std::string, WorldSession::SelectionCount> WorldSession::selectionCounts() const
{
    std::map<std::string, SelectionCount> result;
    for (const auto& [name, selection] : selections_) {
        result.emplace(name, SelectionCount{selection.samples.size(), selection.placements.size()});
    }
    return result;
}

TerrainPreview WorldSession::previewTerrain(const TerrainStroke& stroke, const World& world,
                                               std::span<const TilePosition> protectedTiles) const
{
    if (!terrainAuthoring_ || stroke.generation != generation_) {
        throw std::invalid_argument("The workspace changed during the terrain stroke");
    }
    return terrainAuthoring_->preview(stroke, world, spawnSource(), protectedTiles);
}

void WorldSession::applyTerrain(TerrainPreview candidate, const World& world,
                                   std::span<const TilePosition> protectedTiles, const Publish& publish)
{
    if (!terrainAuthoring_ || candidate.generation != generation_) {
        throw std::invalid_argument("The workspace changed during the terrain stroke");
    }
    for (const auto& finding : candidate.findings) {
        if (finding.kind == TerrainFinding::Kind::Error) {
            throw std::invalid_argument(finding.message);
        }
    }
    if (candidate.edit.empty()) {
        return;
    }
    if (executingBatch_) {
        terrainAuthoring_->apply(
            candidate.edit, world, spawnSource(),
            protectedTiles, publish);
        ++generation_;
        return;
    }

    history_.reserve(history_.size() + 1);
    terrainAuthoring_->apply(candidate.edit, world, spawnSource(), protectedTiles, publish);
    history_.resize(cursor_);
    history_.push_back(std::move(candidate.edit));
    ++cursor_;
    ++generation_;
}

void WorldSession::replay(const Entry& entry, bool reverse,
                             const World& world, std::span<const TilePosition> protectedTiles,
                             const Publish& publish)
{
    if (const auto* placement = std::get_if<PlacementEdit>(&entry)) {
        if (!reverse) {
            transact(*placement, world, protectedTiles, publish);
            return;
        }
        auto inverse = *placement;
        for (auto& change : inverse.placements) {
            std::swap(change.before, change.after);
        }
        for (auto& change : inverse.groups) {
            std::swap(change.before, change.after);
        }
        transact(inverse, world, protectedTiles, publish);
        return;
    }
    if (const auto* composite = std::get_if<std::shared_ptr<CompositeEdit>>(&entry)) {
        replayComposite(**composite, reverse, world, protectedTiles, publish);
        return;
    }
    auto edit = std::get<TerrainEdit>(entry);
    if (reverse) {
        for (auto& corner : edit.corners) {
            std::swap(corner.beforeTicks, corner.afterTicks);
        }
        for (auto& cell : edit.cells) {
            std::swap(cell.before, cell.after);
        }
    }
    terrainAuthoring_->apply(edit, world, spawnSource(), protectedTiles, publish);
}

void WorldSession::undo(const World& world, std::span<const TilePosition> protectedTiles,
                           const Publish& publish)
{
    if (canUndo()) {
        replay(history_[cursor_ - 1], true, world, protectedTiles, publish);
        --cursor_;
        ++generation_;
    }
}

void WorldSession::redo(const World& world, std::span<const TilePosition> protectedTiles,
                           const Publish& publish)
{
    if (canRedo()) {
        replay(history_[cursor_], false, world, protectedTiles, publish);
        ++cursor_;
        ++generation_;
    }
}

} // namespace eld::forge
