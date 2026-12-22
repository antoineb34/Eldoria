#pragma once

#include "explorer/WorldProceduralTools.h"
#include "world/Position.h"

#include <optional>

namespace eld::elforge {

// Only controls and query results live in the inspector. No world, placement
// pointers or native payloads survive the workspace lock.
struct WorldInspector {
    std::optional<std::uint16_t> region;
    std::string draft;
    std::uint64_t revision = 0;
    int scenePlane = -1;
    std::optional<world::TerrainLayerPosition> lastPick;
    bool followPick = true;
    forge::WorldArea area;
    int surface = 0, shape = 0, turns = 1, flags = 0, clear = 0;
    int copyDestination = 1;
    std::array<int,2> routeEnd{};
    std::string route;
    int scope = 0, operation = 0, replacement = 0;
    std::array<int,2> offset{};
    int rotation = 0;
    bool filter = false;
    int definition = 0;
    std::array<char,65> label{};
    std::string selection, assignee;
    std::optional<forge::PlacementGroupId> group;
    int additionalRegion = 0;
    WorldProceduralTools procedural;
};

}
