#include "PlacementEditor.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace eld::runtime::map {
namespace {
using eld::world::TilePosition;
using eld::world::World;

PlacementId importedId(std::uint16_t region, std::size_t index)
{
    return PlacementId{(static_cast<std::uint64_t>(region) << 32) + index + 1};
}

auto spawnKey(const eld::map::MapLocationSpawn& spawn)
{
    return std::tuple{spawn.id, spawn.plane, spawn.x, spawn.y};
}

std::uint16_t owningRegion(TilePosition tile)
{
    const auto region = World::regionId(World::regionCoordAt(tile));
    if (!region) {
        throw std::invalid_argument("Tile is outside the native map");
    }
    return *region;
}

} // namespace

PlacementEditor::PlacementEditor(const eld::map::MapLoader& maps,
                                 const eld::location::LocationLoader& definitions,
                                 PlacementIdentities identities, std::uint64_t nextId)
    : maps_(maps), definitions_(definitions), identities_(std::move(identities)), nextId_(nextId)
{
    if (nextId_ < FirstNewId) {
        throw std::invalid_argument("Invalid next placement identity");
    }
    std::set<PlacementId> used;
    for (const auto& [region, ids] : identities_) {
        if (maps_.locations(region).size() != ids.size()) {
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
}

const eld::map::MapLocationData& PlacementEditor::spawns(std::uint16_t region) const
{
    const auto edited = editedSpawns_.find(region);
    return edited == editedSpawns_.end() ? maps_.locations(region) : edited->second;
}

std::optional<Placement> PlacementEditor::placementAt(std::uint16_t region, std::size_t index) const
{
    const auto& records = spawns(region);
    if (index >= records.size()) {
        return std::nullopt;
    }
    const auto ids = identities_.find(region);
    const auto id = ids == identities_.end() ? importedId(region, index) : ids->second.at(index);
    return Placement{id, region, records[index]};
}

std::optional<Placement> PlacementEditor::find(PlacementId id) const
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
    if (value < FirstNewId && ordinal != 0 && !identities_.contains(region) && maps_.contains(region)) {
        return placementAt(region, ordinal - 1);
    }
    return std::nullopt;
}

Placement PlacementEditor::create(std::uint16_t definition, std::uint8_t shape,
                                  eld::world::TerrainLayerPosition anchor) const
{
    return at({PlacementId{nextId_}, 0, {.id = definition, .type = shape}}, anchor);
}

Placement PlacementEditor::at(Placement placement, eld::world::TerrainLayerPosition anchor)
{
    if (anchor.sourcePlane < 0 || anchor.sourcePlane >= static_cast<int>(eld::map::PlaneCount)) {
        throw std::invalid_argument("Invalid source plane");
    }
    placement.region = owningRegion({anchor.x, anchor.y, 0});
    placement.spawn.x = static_cast<std::uint8_t>(anchor.x % World::RegionSize);
    placement.spawn.y = static_cast<std::uint8_t>(anchor.y % World::RegionSize);
    placement.spawn.plane = static_cast<std::uint8_t>(anchor.sourcePlane);
    return placement;
}

eld::world::TerrainLayerPosition PlacementEditor::anchor(const Placement& placement)
{
    const auto coord = World::regionCoordFromId(placement.region);
    return {World::RegionSize * coord.x + placement.spawn.x,
            World::RegionSize * coord.y + placement.spawn.y, placement.spawn.plane};
}

eld::world::Location PlacementEditor::preview(const Placement& placement,
                                               const eld::world::Terrain& terrain) const
{
    return builder_.preview(placement.region, placement.spawn, spawns(placement.region), maps_, definitions_, terrain);
}

void PlacementEditor::transact(std::span<const PlacementChange> changes, const World& world,
                               std::span<const TilePosition> protectedTiles, const Publish& publish)
{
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

    PlacementUpdate update;
    std::set<std::uint16_t> collision;
    const auto affect = [&](const Placement& placement) {
        if (!maps_.contains(placement.region) || placement.spawn.plane >= eld::map::PlaneCount ||
            placement.spawn.x >= World::RegionSize || placement.spawn.y >= World::RegionSize ||
            placement.spawn.rotation > 3 || placement.spawn.type > 63) {
            throw std::invalid_argument("Placement is outside the native map");
        }
        update.scenery.insert(placement.region);
        collision.insert(placement.region);
        const auto* current = world.region(placement.region);
        auto offscreen = current ? std::nullopt : std::optional{builder_.build(placement.region, maps_, definitions_,
            [this](auto region) -> const auto& { return spawns(region); })};
        const auto resolved = preview(placement, (current ? current : &*offscreen)->terrain);
        const auto addTile = [&](TilePosition position) {
            const auto id = World::regionId(World::regionCoordAt(position));
            if (id && maps_.contains(*id)) {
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

    const SpawnSource source = [&](std::uint16_t region) -> const auto& {
        const auto edited = nextSpawns.find(region);
        return edited == nextSpawns.end() ? maps_.locations(region) : edited->second;
    };
    for (const auto region : collision) {
        if (const auto* loaded = world.region(region)) {
            update.regions.push_back(builder_.build(region, maps_, definitions_, source, &loaded->terrain));
            for (const auto& tile : protectedTiles) {
                const auto& map = update.regions.back().collision;
                if (map.contains(tile) && map.blocked(tile)) {
                    throw std::invalid_argument("Placement would block the player or playtest spawn");
                }
            }
        }
    }

    publish(std::move(update));
    editedSpawns_.swap(nextSpawns);
    identities_.swap(nextIdentities);
    changed_.swap(nextChanged);
}

void PlacementEditor::apply(PlacementChange change, const World& world,
                            std::span<const TilePosition> protectedTiles, const Publish& publish)
{
    applyTogether({change}, world, protectedTiles, publish);
}

void PlacementEditor::applyTogether(std::vector<PlacementChange> changes, const World& world,
                                    std::span<const TilePosition> protectedTiles, const Publish& publish)
{
    std::erase_if(changes, [](const PlacementChange& change) { return change.before == change.after; });
    if (changes.empty()) {
        return;
    }
    auto nextId = nextId_;
    for (const auto& change : changes) {
        if (!change.before) {
            if (change.after->id != PlacementId{nextId} || nextId == std::numeric_limits<std::uint64_t>::max()) {
                throw std::invalid_argument("Invalid new placement identity");
            }
            ++nextId;
        }
    }
    history_.reserve(history_.size() + 1);
    transact(changes, world, protectedTiles, publish);
    nextId_ = nextId;
    history_.resize(cursor_);
    history_.push_back(std::move(changes));
    ++cursor_;
}

void PlacementEditor::undo(const World& world, std::span<const TilePosition> protectedTiles,
                           const Publish& publish)
{
    if (canUndo()) {
        auto inverse = history_[cursor_ - 1];
        for (auto& change : inverse) {
            std::swap(change.before, change.after);
        }
        transact(inverse, world, protectedTiles, publish);
        --cursor_;
    }
}

void PlacementEditor::redo(const World& world, std::span<const TilePosition> protectedTiles,
                           const Publish& publish)
{
    if (canRedo()) {
        transact(history_[cursor_], world, protectedTiles, publish);
        ++cursor_;
    }
}

} // namespace eld::runtime::map
