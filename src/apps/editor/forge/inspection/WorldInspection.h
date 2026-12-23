#pragma once

#include "definition/floor/FloorStore.h"
#include "world/WorldSession.h"

#include <nlohmann/json_fwd.hpp>

namespace eld::forge {

class WorldInspection {
public:
    WorldInspection(const cache::Cache& cache, const CommandSequence& recipe);

    std::set<assets::region::RegionId> execute(const CommandSequence& recipe);
    const world::World& world() const { return world_; }

    void undo();
    void redo();
    std::vector<assets::region::RegionId> commit(
        assets::region::RegionStore& destination);
    const WorldSession& session() const { return session_; }
    const floor::FloorStore& floors() const { return floors_; }

    nlohmann::json contour(const nlohmann::json& arguments) const;
    nlohmann::json tile(world::TerrainLayerPosition position, world::TileLocalPosition sample) const;
    nlohmann::json placements(const WorldArea& area, std::size_t limit, std::size_t offset,
                              std::optional<PlacementId> placement = {}, std::optional<PlacementGroupId> group = {}) const;
    nlohmann::json path(world::TilePosition source, world::TilePosition destination) const;
    nlohmann::json regions(std::string_view groupLabel = {}) const;

private:
    assets::region::RegionStore regions_;
    location::LocationStore locations_;
    floor::FloorStore floors_;
    WorldSession session_;
    world::World world_;
};

}
