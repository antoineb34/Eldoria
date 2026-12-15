#pragma once

#include <cstdint>

namespace eld::world
{

    enum class QuarterTurn : std::uint8_t
    {
        Zero = 0,
        One = 1,
        Two = 2,
        Three = 3
    };

    constexpr std::uint8_t quarterTurns(
        QuarterTurn rotation)
    {
        return static_cast<std::uint8_t>(
            rotation);
    }

    enum class FacingDirection : std::uint8_t
    {
        North, NorthEast, East, SouthEast, South, SouthWest, West, NorthWest
    };

    // The arguments describe an adjacent, nonzero move, with positive y north.
    constexpr FacingDirection facingForStep(int dx, int dy) noexcept
    {
        constexpr FacingDirection directions[3][3] = {
            {FacingDirection::SouthWest, FacingDirection::West, FacingDirection::NorthWest},
            {FacingDirection::South, FacingDirection::South, FacingDirection::North},
            {FacingDirection::SouthEast, FacingDirection::East, FacingDirection::NorthEast}
        };
        return directions[dx + 1][dy + 1];
    }

    struct TilePosition
    {
        int x = 0;
        int y = 0;

        // Effective World plane.
        int plane = 0;

        bool operator==(
            const TilePosition &) const = default;
    };

    struct TerrainLayerPosition
    {
        int x = 0;
        int y = 0;

        // Source terrain layer before bridge-plane projection.
        int sourcePlane = 0;

        bool operator==(
            const TerrainLayerPosition &) const = default;
    };

    struct TileLocalPosition
    {
        // Normalized position inside one tile:
        //
        // x: 0 west -> 1 east
        // y: 0 south -> 1 north
        float x = 0.0f;
        float y = 0.0f;

        bool operator==(
            const TileLocalPosition &) const = default;
    };

    struct WorldPosition
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;

        bool operator==(
            const WorldPosition &) const = default;
    };

    struct TerrainOrigin
    {
        // Absolute tile coordinate of this region's local (0,0).
        int x = 0;
        int y = 0;

        bool operator==(
            const TerrainOrigin &) const = default;
    };

}
