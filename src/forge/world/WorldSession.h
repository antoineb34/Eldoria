#pragma once

#include <array>
#include <compare>
#include <map>
#include <set>
#include <span>
#include <string>
#include <variant>

#include "RegionDraft.h"
#include "region/RegionEncoder.h"
#include "WorldTarget.h"
#include "WorldCommand.h"
#include "session/Validation.h"
#include "world/terrain/TerrainEditing.h"
#include "world/World.h"

namespace eld::floor { class FloorStore; }

namespace eld::forge {

enum class PlacementId : std::uint64_t {};

struct Placement {
    PlacementId id;
    std::uint16_t region;
    eld::assets::region::Region::Location spawn;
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

struct CommandSequence;

class WorldSession {
public:
    using Publish = std::function<void(PlacementUpdate)>;

    WorldSession(const eld::assets::region::RegionStore& maps, const eld::location::LocationStore& definitions,
                    PlacementIdentities identities = {}, std::uint64_t nextId = FirstNewId,
                    PlacementGroups groups = {}, std::uint64_t nextGroupId = 1,
                    TerrainEditing* terrainAuthoring = nullptr);

    WorldSession(const cache::Cache& cache, const assets::region::RegionStore& regions,
                 const location::LocationStore& definitions);
    void open(WorldTarget target);
    const WorldTarget& target() const { return target_; }
    void execute(const CommandSequence& sequence, const floor::FloorStore* floors = nullptr,
                 std::span<const world::TilePosition> protectedTiles = {});
    // Keep a caller-owned preview synchronized without reconstructing its unchanged regions.
    std::set<assets::region::RegionId> execute(CommandSequence const& sequence, world::World& preview,
                 const floor::FloorStore* floors = nullptr, std::span<const world::TilePosition> protectedTiles = {});
    world::World preview() const;
    struct SelectionCount { std::size_t samples, placements; };
    std::map<std::string, SelectionCount> selectionCounts() const;
    Validation validate() const;
    void writePreview(const cache::Cache& destination) const;
    std::vector<assets::region::RegionId> commit(assets::region::RegionStore& destination);
    void revert();
    assets::region::Region sourceRegion(assets::region::RegionId id) const;
    assets::region::RegionPayloads exportRegion(assets::region::RegionId id) const;

    const std::vector<eld::assets::region::Region::Location>& spawns(std::uint16_t region) const;
    std::optional<Placement> placementAt(std::uint16_t region, std::size_t index) const;
    std::optional<Placement> find(PlacementId id) const;
    Placement create(std::uint16_t definition, std::uint8_t shape, eld::world::TerrainLayerPosition anchor) const;
    static Placement at(Placement placement, eld::world::TerrainLayerPosition anchor);
    static eld::world::TerrainLayerPosition anchor(const Placement& placement);
    eld::world::Location preview(const Placement& placement, const eld::world::Region& region) const;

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
    std::shared_ptr<const assets::region::Region> terrainSnapshot(assets::region::RegionId id) const;
    std::set<assets::region::RegionId> terrainRegions() const { return terrainAuthoring_->editedRegions(); }
    std::vector<RegionDraft> drafts() const;
    std::vector<std::shared_ptr<const assets::region::Region>> dependencies() const;
    std::vector<assets::region::RegionId> absentDependencies() const;

    bool canUndo() const { return cursor_ > 0; }
    bool canRedo() const { return cursor_ < history_.size(); }
    bool dirty() const { return !drafts().empty(); }
    const std::set<std::uint16_t>& changedRegions() const { return changed_; }
    const PlacementIdentities& identities() const { return identities_; }
    std::uint64_t nextId() const { return nextId_; }
    const PlacementGroups& groups() const { return groups_; }
    std::uint64_t nextGroupId() const { return nextGroupId_; }
    static constexpr std::uint64_t FirstNewId = std::uint64_t{1} << 63;

private:
    friend class PublicationPlan;
    friend class PlaytestSnapshot;
    std::vector<assets::region::RegionId> writeDraft(assets::region::RegionStore& destination) const;
    void transact(const PlacementEdit& edit, const eld::world::World& world,
                  std::span<const eld::world::TilePosition> protectedTiles, const Publish& publish);

    eld::world::SpawnSource spawnSource() const;
    eld::world::Region buildRegion(std::uint16_t region, const eld::world::SpawnSource& spawns) const;
    struct Selection {
        std::vector<world::TerrainLayerPosition> samples;
        std::vector<PlacementId> placements;
    };
    struct Checkpoint;
    struct CompositeEdit;
    using Entry = std::variant<PlacementEdit, TerrainEdit, std::shared_ptr<CompositeEdit>>;

    std::shared_ptr<Checkpoint> checkpoint() const;
    void restore(const Checkpoint& state);
    std::set<assets::region::RegionId> editedRegionIds() const;
    std::set<assets::region::RegionId> previewRegionIds() const;
    void run(const WorldCommand& command, world::World& world, const floor::FloorStore* floors,
             std::span<const world::TilePosition> protectedTiles, std::set<assets::region::RegionId>& changed);
    void requireRecipeTarget(const CommandSequence& sequence);
    std::set<assets::region::RegionId> executeInWorld(const CommandSequence& sequence, world::World& world,
             const floor::FloorStore* floors, std::span<const world::TilePosition> protectedTiles, bool extendPreview);
    void replayComposite(const CompositeEdit& edit, bool reverse, const world::World& world,
                         std::span<const world::TilePosition> protectedTiles, const Publish& publish);
    void replay(const Entry& entry, bool reverse,
                const eld::world::World& world, std::span<const eld::world::TilePosition> protectedTiles,
                const Publish& publish);
    std::shared_ptr<const assets::region::Region> base(assets::region::RegionId id) const;
    bool hasRegion(assets::region::RegionId id) const;
    std::shared_ptr<const assets::region::Region> requireTerrain(assets::region::RegionId id) const;
    const eld::assets::region::RegionStore& maps_;
    mutable std::map<assets::region::RegionId, std::shared_ptr<const assets::region::Region>> baselines_;
    std::map<assets::region::RegionId, std::shared_ptr<const assets::region::Region>> newRegions_;
    std::unique_ptr<TerrainEditing> ownedTerrain_;
    const eld::location::LocationStore& definitions_;
    PlacementIdentities identities_;
    std::map<std::uint16_t, std::vector<eld::assets::region::Region::Location>> editedSpawns_;
    std::set<std::uint16_t> changed_;
    PlacementGroups groups_;
    std::uint64_t nextGroupId_;
    std::vector<Entry> history_;
    WorldTarget target_;
    std::map<std::string, Selection> selections_;
    std::shared_ptr<Checkpoint> opened_;
    std::optional<std::array<std::vector<std::uint8_t>, 4>> definitionTables_;
    TerrainEditing* terrainAuthoring_;
    EditGeneration generation_ = 0;
    std::size_t cursor_ = 0;
    bool executingBatch_ = false;
    std::uint64_t nextId_;
    eld::world::RegionLoader loader_;
};

} // namespace eld::forge
