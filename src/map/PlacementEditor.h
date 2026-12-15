#pragma once

#include <compare>
#include <map>
#include <set>
#include <span>
#include <string>
#include <variant>

#include "TerrainAuthoring.h"
#include "world/World.h"

namespace eld::runtime::map {

enum class PlacementId : std::uint64_t {};

struct Placement {
    PlacementId id;
    std::uint16_t region;
    eld::region::RegionData::Location spawn;
    bool operator==(const Placement&) const = default;
};

using PlacementIdentities = std::map<std::uint16_t, std::vector<PlacementId>>;

struct PlacementChange {
    std::optional<Placement> before;
    std::optional<Placement> after;
};

enum class PlacementGroupId : std::uint64_t {};

struct PlacementGroup {
    PlacementGroupId id;
    std::string name;
    eld::world::TerrainLayerPosition pivot;
    std::vector<PlacementId> members;
    bool operator==(const PlacementGroup&) const = default;
};

using PlacementGroups = std::map<PlacementGroupId, PlacementGroup>;

struct PlacementGroupChange {
    std::optional<PlacementGroup> before;
    std::optional<PlacementGroup> after;
};

struct PlacementEdit {
    std::vector<PlacementChange> placements;
    std::vector<PlacementGroupChange> groups;
};

using PlacementUpdate = AuthoringRegionUpdate;

class PlacementEditor {
public:
    using Publish = std::function<void(PlacementUpdate)>;

    PlacementEditor(const eld::region::RegionStore& maps, const eld::location::LocationLoader& definitions,
                    PlacementIdentities identities = {}, std::uint64_t nextId = FirstNewId,
                    PlacementGroups groups = {}, std::uint64_t nextGroupId = 1,
                    TerrainAuthoring* terrainAuthoring = nullptr);

    const std::vector<eld::region::RegionData::Location>& spawns(std::uint16_t region) const;
    std::optional<Placement> placementAt(std::uint16_t region, std::size_t index) const;
    std::optional<Placement> find(PlacementId id) const;
    Placement create(std::uint16_t definition, std::uint8_t shape, eld::world::TerrainLayerPosition anchor) const;
    static Placement at(Placement placement, eld::world::TerrainLayerPosition anchor);
    static eld::world::TerrainLayerPosition anchor(const Placement& placement);
    eld::world::Location preview(const Placement& placement, const eld::world::Terrain& terrain) const;

    const PlacementGroup* groupFor(PlacementId id) const;
    PlacementGroup makeGroup(std::string name, eld::world::TerrainLayerPosition pivot,
                             std::vector<PlacementId> members) const;
    PlacementEdit transform(std::span<const PlacementId> selection, eld::world::TerrainLayerPosition origin,
                            eld::world::TerrainLayerPosition target, int turns, bool duplicate) const;
    void applyEdit(PlacementEdit edit, const eld::world::World& world,
                   std::span<const eld::world::TilePosition> protectedTiles, const Publish& publish);

    void apply(PlacementChange change, const eld::world::World& world,
               std::span<const eld::world::TilePosition> protectedTiles, const Publish& publish);
    // A selection of placements can move as one command and one history entry.
    void applyTogether(std::vector<PlacementChange> changes, const eld::world::World& world,
                       std::span<const eld::world::TilePosition> protectedTiles, const Publish& publish);
    void undo(const eld::world::World& world, std::span<const eld::world::TilePosition> protectedTiles,
              const Publish& publish);
    void redo(const eld::world::World& world, std::span<const eld::world::TilePosition> protectedTiles,
              const Publish& publish);

    bool canEditTerrain() const { return terrainAuthoring_ != nullptr; }
    EditGeneration generation() const { return generation_; }
    TerrainPreview previewTerrain(const TerrainStroke& stroke, const eld::world::World& world,
                                  std::span<const eld::world::TilePosition> protectedTiles) const;
    void applyTerrain(TerrainPreview candidate, const eld::world::World& world,
                      std::span<const eld::world::TilePosition> protectedTiles, const Publish& publish);
    const eld::region::RegionData& terrain(std::uint16_t region) const;
    NativeTerrainPayloads terrainPayloads() const;

    bool canUndo() const { return cursor_ > 0; }
    bool canRedo() const { return cursor_ < history_.size(); }
    bool dirty() const { return !changed_.empty(); }
    const std::set<std::uint16_t>& changedRegions() const { return changed_; }
    const PlacementIdentities& identities() const { return identities_; }
    std::uint64_t nextId() const { return nextId_; }
    const PlacementGroups& groups() const { return groups_; }
    std::uint64_t nextGroupId() const { return nextGroupId_; }
    static constexpr std::uint64_t FirstNewId = std::uint64_t{1} << 63;

private:
    void transact(const PlacementEdit& edit, const eld::world::World& world,
                  std::span<const eld::world::TilePosition> protectedTiles, const Publish& publish);

    SpawnSource spawnSource() const;
    eld::world::Region buildRegion(std::uint16_t region, const SpawnSource& spawns,
                                  const eld::world::Terrain* loadedTerrain = nullptr) const;
    void replay(const std::variant<PlacementEdit, TerrainEdit>& entry, bool reverse,
                const eld::world::World& world, std::span<const eld::world::TilePosition> protectedTiles,
                const Publish& publish);
    const eld::region::RegionStore& maps_;
    const eld::location::LocationLoader& definitions_;
    PlacementIdentities identities_;
    std::map<std::uint16_t, std::vector<eld::region::RegionData::Location>> editedSpawns_;
    std::set<std::uint16_t> changed_;
    PlacementGroups groups_;
    std::uint64_t nextGroupId_;
    std::vector<std::variant<PlacementEdit, TerrainEdit>> history_;
    TerrainAuthoring* terrainAuthoring_;
    EditGeneration generation_ = 0;
    std::size_t cursor_ = 0;
    std::uint64_t nextId_;
    RegionBuilder builder_;
};

} // namespace eld::runtime::map
