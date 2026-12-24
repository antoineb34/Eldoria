#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include "world/region/Tile.h"

namespace eld::world {

inline constexpr float TileSize = 1.0f;

struct Corner {
    Position position;
    float height = 0.0f;
};

struct TerrainCornerHeights {
    float southwest = 0.0f;
    float southeast = 0.0f;
    float northeast = 0.0f;
    float northwest = 0.0f;

    float average() const;
};

class Terrain {
public:
    static constexpr int Size = 64;
    static constexpr int BorderWidth = 5;
    static constexpr int CornerSize = Size + 1;
    static constexpr std::size_t TileCount = Size * Size;
    static constexpr std::size_t CornerCount = CornerSize * CornerSize;

    Terrain();
    explicit Terrain(std::uint8_t scenePlane);

    static bool contains(Position position);
    Tile& tile(Position position);
    const Tile& tile(Position position) const;
    Corner& corner(Position position);
    const Corner& corner(Position position) const;

    // Sampling can cross a region boundary. Local tile and corner access stays strict.
    void setBorderSample(Position position, float height, std::optional<FloorId> underlay);
    std::optional<float> sampleHeight(Position position) const;
    std::optional<FloorId> sampleUnderlay(Position position) const;

    std::span<const Tile> tiles() const { return tiles_; }
    std::span<const Corner> corners() const { return corners_; }
    TerrainCornerHeights cornerHeights(Position position) const;
    float heightAt(Position position, TileLocalPosition local) const;

private:
    struct BorderSample {
        std::optional<float> height;
        std::optional<FloorId> underlay;
    };

    std::vector<Tile> tiles_;
    std::vector<Corner> corners_;
    std::vector<BorderSample> border_;
};

}
