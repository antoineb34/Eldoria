#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include "world/WorldCommand.h"

namespace eld::elforge {

// All samples are absolute tiles on the layer picked at press time. A stroke
// can span several regions, but is submitted as one Forge command sequence.
struct SurfacePaintGesture {
    std::uint16_t region;
    forge::EditGeneration generation;
    int sourcePlane;
    int radius;
    forge::SurfaceOperation operation;
    int value;

    struct Tile {
        int y, x; // Row order permits contiguous runs without a second sort.
        auto operator<=>(const Tile&) const = default;
    };
    std::set<Tile> tiles;
    std::optional<world::TerrainLayerPosition> cursor;

    static void footprint(int x, int y, int radius, const auto& visit) {
        // Radius 1 is a single tile, including at the edge of a region.
        const int reach = std::clamp(radius, 1, 8) - 1;
        for (int dy = -reach; dy <= reach; ++dy)
            for (int dx = -reach; dx <= reach; ++dx)
                if (dx * dx + dy * dy <= reach * reach)
                    visit(x + dx, y + dy);
    }

    void move(world::TerrainLayerPosition point) {
        if (point.sourcePlane != sourcePlane) {
            cursor.reset();
            return;
        }
        const auto start = cursor.value_or(point);
        const int dx = point.x - start.x;
        const int dy = point.y - start.y;
        const int steps = std::max(std::abs(dx), std::abs(dy));
        for (int i = cursor ? 1 : 0; i <= steps; ++i) {
            const double fraction = steps ? double(i) / steps : 0;
            footprint(start.x + int(std::lround(dx * fraction)),
                      start.y + int(std::lround(dy * fraction)), radius,
                      [&](int x, int y) { tiles.emplace(y, x); });
        }
        cursor = point;
    }

    std::vector<forge::WorldCommand> commands() const {
        std::vector<forge::WorldCommand> result;
        auto it = tiles.begin();
        while (it != tiles.end()) {
            const auto first = *it++;
            int width = 1;
            while (it != tiles.end() && it->y == first.y &&
                   it->x == first.x + width) {
                ++width;
                ++it;
            }
            result.emplace_back(forge::EditSurface{
                operation, forge::WorldArea{first.x, first.y, width, 1, sourcePlane}, value
            });
        }
        return result;
    }
};

} // namespace eld::elforge
