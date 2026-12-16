#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace eld::assets::region {

using RegionId = std::uint16_t;

enum class TileFlag : std::uint8_t {
    Solid = 0x01,
    Bridge = 0x02,
    Roof = 0x04,
    ForceLevelZero = 0x08,
    LowMemoryHidden = 0x10,
    Unknown20 = 0x20
};

constexpr std::uint8_t tileFlagMask(TileFlag flag) {
    return static_cast<std::uint8_t>(flag);
}

constexpr bool hasTileFlag(std::uint8_t flags, TileFlag flag) {
    return (flags & tileFlagMask(flag)) != 0;
}

struct Region {
    static constexpr int Size = 64;
    static constexpr std::size_t LevelCount = 4;
    static constexpr std::size_t TileCount = LevelCount * Size * Size;

    struct Position {
        int x = 0;
        int y = 0;

        bool operator==(const Position&) const = default;
    };

    struct Tile {
        int height = 0;

        // Native floor IDs. Zero is absent and a nonzero ID selects definition ID - 1.
        std::uint8_t underlay = 0;
        std::uint8_t overlay = 0;
        std::uint8_t shape = 0;
        std::uint8_t rotation = 0;
        std::uint8_t flags = 0;

        constexpr bool hasFlag(TileFlag flag) const {
            return hasTileFlag(flags, flag);
        }

        bool operator==(const Tile&) const = default;
    };

    struct Location {
        std::uint16_t definitionId = 0;
        std::uint8_t level = 0;
        Position position;
        std::uint8_t shape = 0;
        std::uint8_t rotation = 0;

        bool operator==(const Location&) const = default;
    };

    RegionId id = 0;
    std::array<Tile, TileCount> tiles{}; // Native level, X, Y order.
    std::vector<Location> locations;

    static std::size_t tileIndex(std::size_t level, Position position) {
        if (level >= LevelCount || position.x < 0 || position.x >= Size ||
            position.y < 0 || position.y >= Size) {
            throw std::out_of_range("Terrain tile coordinates are outside the region");
        }
        return level * Size * Size + position.x * Size + position.y;
    }

    Tile& tile(std::size_t level, Position position) {
        return tiles[tileIndex(level, position)];
    }

    const Tile& tile(std::size_t level, Position position) const {
        return tiles[tileIndex(level, position)];
    }

    bool operator==(const Region&) const = default;
};

}
