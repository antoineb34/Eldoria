#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "world/Position.h"

namespace eld::location { struct LocationDefinition; }

namespace eld::world
{

    struct Location
    {
        std::uint16_t id = 0;

        // Tile occupied by this location.
        //
        // Coordinates are absolute World tile coordinates.
        // plane is the effective World plane.
        TilePosition tile{};

        // The source plane owns the anchor. The tile above carries the effective plane.
        std::uint8_t sourcePlane = 0;
        std::size_t ordinal = 0;

        // Resolved position in legacy east, height, north order.
        WorldPosition position{};

        // Location shape/type from the map.
        std::uint8_t shape = 0;

        QuarterTurn rotation =
            QuarterTurn::Zero;

        // Rotation-aware size in tiles.
        int footprintWidth = 1;
        int footprintLength = 1;

        // Whether this placed location contributes to
        // walking collision.
        bool solid = false;

        // True when the location definition exposes at least
        // one player action.
        bool interactable = false;

        // Terrain underneath this location:
        //
        // SW, SE, NE, NW
        //
        // Used by terrain-contoured location models.
        std::array<float, 4> groundHeights{};

        std::shared_ptr<const eld::location::LocationDefinition> definition;
    };

}
