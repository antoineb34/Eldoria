#pragma once

#include <optional>
#include <vector>

#include "world/Position.h"
#include "world/World.h"


namespace eld::world
{

    enum class PathStatus
    {
        Success,
        SameTile,
        PlaneMismatch,
        RegionMissing,
        CrossRegionUnsupported,
        InvalidRegion,
        NotFound,
        BrokenParentChain
    };


    struct PathResult
    {
        PathStatus status =
            PathStatus::NotFound;

        std::vector<TilePosition>
            tiles;

        int steps = 0;
        int turns = 0;
    };


    struct PathBounds
    {
        // Half-open absolute tile rectangle. Both endpoints use the same plane.
        int minX;
        int minY;
        int maxX;
        int maxY;
    };

    class Pathfinder
    {
    public:
        PathResult findPath(
            const World& world,
            const TilePosition& source,
            const TilePosition& destination,
            std::optional<PathBounds> bounds = std::nullopt
        ) const;
    };

}
