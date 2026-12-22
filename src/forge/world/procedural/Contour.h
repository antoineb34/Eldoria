#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "world/procedural/ProceduralCommands.h"
#include "world/terrain/TerrainEditing.h"

namespace eld::forge {

class WorldSession;

struct ContourSource {
    int ticks; // Southwest corner.
    std::uint8_t overlay; // Stored value (zero means bare).
};

struct ContourTile {
    world::TerrainLayerPosition position;
    std::uint64_t coverage; // 8 x 8 fitted mask, bit zero is southwest.
    std::uint8_t shape;
    world::QuarterTurn turn;
    std::uint8_t previousOverlay;
    bool skipped;
    std::optional<bool> solid; // Empty preserves the tile flag.
};

struct ContourPlan {
    TerrainStroke stroke;
    std::vector<ContourTile> tiles;
    std::size_t partial = 0;
    std::size_t preserved = 0;
    std::size_t overwritten = 0;
    std::size_t setSolid = 0;
    std::size_t clearSolid = 0;
};

// The inspector, dry run and actual transaction all fit the same geometry.
// The returned stroke still goes through native floor, height and edit checks.
using ContourSampler = std::function<ContourSource(world::TerrainLayerPosition)>;
ContourPlan planContour(const GradeCorridor& item, const ContourSampler& source);
ContourPlan planContour(const GradeCorridor& item, const WorldSession& session);

}
