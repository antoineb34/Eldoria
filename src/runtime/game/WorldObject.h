#pragma once

#include <cstdint>
#include <string>
#include <variant>

#include "world/Position.h"

namespace eld::game
{
    enum class WorldObjectId : std::uint32_t {};
    enum class TreeId : std::uint32_t {};
    enum class RockId : std::uint32_t {};

    struct ObjectRef
    {
        WorldObjectId id{};
        std::uint64_t revision = 0;

        bool operator==(const ObjectRef&) const = default;
    };

    struct TreeSpawn
    {
        std::string placementKey;
        TreeId tree{};
        world::TilePosition anchor;
        // Dimensions are already rotated into world axes.
        int width = 1;
        int length = 1;
    };

    struct RockSpawn
    {
        std::string placementKey;
        RockId rock{};
        world::TilePosition anchor;
        int width = 1;
        int length = 1;
    };

    struct ObjectPlacement
    {
        std::string placementKey;
        world::TilePosition anchor;
        int width = 1;
        int length = 1;
    };

    struct WorldObject
    {
        ObjectRef ref;
        ObjectPlacement placement;
        std::variant<TreeId, RockId> definition;
        // A due tick denotes the depleted stage. Use wide deadlines to avoid wrapping.
        std::uint64_t respawnTick = 0;

        bool ready() const noexcept { return respawnTick == 0; }
    };
}
