#pragma once

#include <compare>
#include <map>
#include <set>
#include <span>

#include "RegionBuilder.h"
#include "world/World.h"

namespace eld::runtime::map {

enum class PlacementId : std::uint64_t {};

struct Placement {
    PlacementId id;
    std::uint16_t region;
    eld::map::MapLocationSpawn spawn;
    bool operator==(const Placement&) const = default;
};

using PlacementIdentities = std::map<std::uint16_t, std::vector<PlacementId>>;

struct PlacementChange {
    std::optional<Placement> before;
    std::optional<Placement> after;
};

struct PlacementUpdate {
    std::vector<eld::world::Region> regions;
    std::set<std::uint16_t> scenery;
};

class PlacementEditor {
public:
    using Publish = std::function<void(PlacementUpdate)>;

    PlacementEditor(const eld::map::MapLoader& maps, const eld::location::LocationLoader& definitions,
                    PlacementIdentities identities = {}, std::uint64_t nextId = FirstNewId);

    const eld::map::MapLocationData& spawns(std::uint16_t region) const;
    std::optional<Placement> placementAt(std::uint16_t region, std::size_t index) const;
    std::optional<Placement> find(PlacementId id) const;
    Placement create(std::uint16_t definition, std::uint8_t shape, eld::world::TerrainLayerPosition anchor) const;
    static Placement at(Placement placement, eld::world::TerrainLayerPosition anchor);
    static eld::world::TerrainLayerPosition anchor(const Placement& placement);
    eld::world::Location preview(const Placement& placement, const eld::world::Terrain& terrain) const;

    void apply(PlacementChange change, const eld::world::World& world,
               std::span<const eld::world::TilePosition> protectedTiles, const Publish& publish);
    // A selection of placements can move as one command and one history entry.
    void applyTogether(std::vector<PlacementChange> changes, const eld::world::World& world,
                       std::span<const eld::world::TilePosition> protectedTiles, const Publish& publish);
    void undo(const eld::world::World& world, std::span<const eld::world::TilePosition> protectedTiles,
              const Publish& publish);
    void redo(const eld::world::World& world, std::span<const eld::world::TilePosition> protectedTiles,
              const Publish& publish);

    bool canUndo() const { return cursor_ > 0; }
    bool canRedo() const { return cursor_ < history_.size(); }
    bool dirty() const { return !changed_.empty(); }
    const std::set<std::uint16_t>& changedRegions() const { return changed_; }
    const PlacementIdentities& identities() const { return identities_; }
    std::uint64_t nextId() const { return nextId_; }
    static constexpr std::uint64_t FirstNewId = std::uint64_t{1} << 63;

private:
    void transact(std::span<const PlacementChange> changes, const eld::world::World& world,
                  std::span<const eld::world::TilePosition> protectedTiles, const Publish& publish);

    const eld::map::MapLoader& maps_;
    const eld::location::LocationLoader& definitions_;
    PlacementIdentities identities_;
    std::map<std::uint16_t, eld::map::MapLocationData> editedSpawns_;
    std::set<std::uint16_t> changed_;
    std::vector<std::vector<PlacementChange>> history_;
    std::size_t cursor_ = 0;
    std::uint64_t nextId_;
    RegionBuilder builder_;
};

} // namespace eld::runtime::map
