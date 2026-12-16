#include "ClassicMinimapMap.h"

#include "image/ImageBuilder.h"
#include "sprite/SpriteBuilder.h"

#include <algorithm>
#include <array>
#include <string_view>
#include <unordered_map>

#include "region/terrain/ClassicTerrainShape.h"
#include "definition/floor/FloorStore.h"
#include "definition/location/LocationDefinition.h"
#include "image/sprite/SpriteStore.h"
#include "image/texture/TextureStore.h"
#include "world/World.h"

namespace eld::graphics {
namespace {

using eld::graphics::RgbaImage;
using eld::graphics::Rgba;
using eld::world::TileLocalPosition;

constexpr int TilePixels = ClassicMinimapPixelsPerTile;
constexpr int LastTilePixel = TilePixels - 1;
constexpr std::string_view SceneSprites = "mapscene.dat";
constexpr std::string_view FunctionSprites = "mapfunction.dat";

struct MapPixel {
    int x;
    int y;
};

MapPixel tileCorner(const ClassicMinimapMap& map, int x, int y) {
    return {
        (x - map.origin.x) * TilePixels,
        static_cast<int>(map.image.height) - (y - map.origin.y + 1) * TilePixels,
    };
}

Rgba& pixelAt(RgbaImage& image, int x, int y) {
    return image.pixels[static_cast<std::size_t>(y) * image.width + x];
}

bool covered(const RgbaImage& image, int x, int y) {
    return x >= 0 && x < static_cast<int>(image.width) && y >= 0 && y < static_cast<int>(image.height)
        && image.pixels[static_cast<std::size_t>(y) * image.width + x].alpha != 0;
}

void paintSceneryPixel(RgbaImage& image, int x, int y, Rgba colour) {
    if (covered(image, x, y)) {
        pixelAt(image, x, y) = colour;
    }
}

Rgba meanTextureColour(const RgbaImage& texture) {
    std::uint64_t red = 0;
    std::uint64_t green = 0;
    std::uint64_t blue = 0;
    std::uint64_t weight = 0;
    for (const auto pixel : texture.pixels) {
        if (pixel.alpha == 0) {
            continue;
        }
        red += pixel.red;
        green += pixel.green;
        blue += pixel.blue;
        ++weight;
    }
    if (weight == 0) {
        return {};
    }
    return {
        static_cast<std::uint8_t>(red / weight),
        static_cast<std::uint8_t>(green / weight),
        static_cast<std::uint8_t>(blue / weight),
        255,
    };
}

Rgba floorColour(const eld::floor::FloorDefinition& floor,
                      const eld::assets::image::TextureStore& textures) {
    constexpr std::uint32_t InvisibleFloor = 0xff00ff;
    if (floor.rgb == InvisibleFloor) {
        return {};
    }
    if (floor.textureId) {
        if (const auto texture = textures.find(*floor.textureId)) {
            const auto colour = meanTextureColour(ImageBuilder{}.build(*texture, ImageBounds::Canvas));
            if (colour.alpha != 0) {
                return colour;
            }
        }
    }
    const auto rgb = floor.secondaryRgb ? floor.secondaryRgb : floor.rgb;
    if (!rgb || *rgb == InvisibleFloor) {
        return {};
    }
    return {
        static_cast<std::uint8_t>(*rgb >> 16),
        static_cast<std::uint8_t>(*rgb >> 8),
        static_cast<std::uint8_t>(*rgb),
        255,
    };
}

class FloorColours {
public:
    FloorColours(const eld::floor::FloorStore& floors, const eld::assets::image::TextureStore& textures)
        : floors_(floors), textures_(textures), floorCount_(floors.count()) {}

    Rgba get(std::optional<eld::world::FloorId> floor) {
        if (!floor || *floor >= floorCount_) {
            return {};
        }
        const auto found = colours_.find(*floor);
        if (found != colours_.end()) {
            return found->second;
        }
        return colours_.emplace(*floor, floorColour(*floors_.read(*floor), textures_)).first->second;
    }

private:
    const eld::floor::FloorStore& floors_;
    const eld::assets::image::TextureStore& textures_;
    std::size_t floorCount_;
    std::unordered_map<eld::world::FloorId, Rgba> colours_;
};

using TileMask = std::uint16_t;

float cross(TileLocalPosition a, TileLocalPosition b, TileLocalPosition p) {
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

TileMask triangleMask(TileLocalPosition a, TileLocalPosition b, TileLocalPosition c) {
    TileMask mask = 0;
    for (int row = 0; row < TilePixels; ++row) {
        for (int column = 0; column < TilePixels; ++column) {
            const TileLocalPosition pixel{
                (column + 0.5f) / TilePixels,
                1.0f - (row + 0.5f) / TilePixels,
            };
            const float ab = cross(a, b, pixel);
            const float bc = cross(b, c, pixel);
            const float ca = cross(c, a, pixel);
            if ((ab >= 0 && bc >= 0 && ca >= 0) || (ab <= 0 && bc <= 0 && ca <= 0)) {
                mask |= TileMask{1} << (row * TilePixels + column);
            }
        }
    }
    return mask;
}

const auto& overlayMasks() {
    // Sample the same overlay triangles used by TerrainBuilder at map pixel centers.
    static const auto masks = [] {
        std::array<std::array<TileMask, 4>, 13> result{};
        for (int shape = 1; shape < static_cast<int>(result.size()); ++shape) {
            const auto& points = terrain::pointPattern(shape);
            const auto& elements = terrain::elementPattern(shape);
            for (int turn = 0; turn < 4; ++turn) {
                const auto local = [&](int index) {
                    const auto type = points[terrain::rotateTriangleIndex(index, turn)];
                    return terrain::point(terrain::rotatePointType(type, turn)).local;
                };
                for (std::size_t entry = 0; entry < elements.size(); entry += 4) {
                    if (elements[entry] == 1) {
                        result[shape][turn] |= triangleMask(
                            local(elements[entry + 1]),
                            local(elements[entry + 2]),
                            local(elements[entry + 3]));
                    }
                }
            }
        }
        return result;
    }();
    return masks;
}

void paintTerrain(ClassicMinimapMap& map, const eld::world::Region& terrain,
                  int plane, FloorColours& colours) {
    const auto& masks = overlayMasks();
    // Draw upward through eligible source layers so a bridge deck covers its lower surface.
    for (std::size_t source = 0; source < eld::world::Region::PlaneCount; ++source) {
        for (std::size_t x = 0; x < terrain.width(); ++x) {
            for (std::size_t y = 0; y < terrain.height(); ++y) {
                const auto position = terrain.layerPosition(source, x, y);
                const auto& tile = terrain.tile(position);
                if (tile.scenePlane != plane || tile.surface.overlayShape() >= masks.size()) {
                    continue;
                }
                const auto underlay = colours.get(tile.surface.underlay);
                const auto overlay = colours.get(tile.surface.overlay);
                if (underlay.alpha == 0 && overlay.alpha == 0) {
                    continue;
                }

                const auto turn = tile.surface.overlay ? eld::world::quarterTurns(tile.surface.rotation) : 0;
                const auto mask = masks[tile.surface.overlayShape()][turn];
                const auto corner = tileCorner(map, position.x, position.y);
                for (int row = 0; row < TilePixels; ++row) {
                    for (int column = 0; column < TilePixels; ++column) {
                        const auto& colour = (mask & (TileMask{1} << (row * TilePixels + column)))
                            ? overlay : underlay;
                        if (colour.alpha != 0) {
                            pixelAt(map.image, corner.x + column, corner.y + row) = colour;
                        }
                    }
                }
            }
        }
    }
}

void paintWall(RgbaImage& image, MapPixel corner, const eld::world::Location& location) {
    const auto colour = location.interactable ? Rgba{238, 0, 0, 255}
                                              : Rgba{238, 238, 238, 255};
    const int turn = eld::world::quarterTurns(location.rotation);
    const auto mark = [&](int dx, int dy) {
        paintSceneryPixel(image, corner.x + dx, corner.y + dy, colour);
    };
    // Native walls face west, north, east and south in turn order.
    const auto edge = [&](int direction) {
        for (int i = 0; i < TilePixels; ++i) {
            switch (direction) {
                case 0: mark(0, i); break;
                case 1: mark(i, 0); break;
                case 2: mark(LastTilePixel, i); break;
                case 3: mark(i, LastTilePixel); break;
            }
        }
    };
    switch (location.shape) {
        case 0:
            edge(turn);
            break;
        case 2:
            edge(turn);
            edge((turn + 1) % 4);
            break;
        case 3:
            mark(turn == 1 || turn == 2 ? LastTilePixel : 0,
                 turn == 2 || turn == 3 ? LastTilePixel : 0);
            break;
        case 9:
            for (int i = 0; i < TilePixels; ++i) {
                mark(i, turn % 2 == 0 ? LastTilePixel - i : i);
            }
            break;
    }
}

void stampSceneSprite(RgbaImage& image, MapPixel corner, const eld::world::Location& location,
                      const RgbaImage& sprite) {
    const int footprintWidth = location.footprintWidth * TilePixels;
    const int footprintHeight = location.footprintLength * TilePixels;
    const int left = corner.x + (footprintWidth - static_cast<int>(sprite.width)) / 2;
    const int footprintTop = corner.y + TilePixels - footprintHeight;
    const int top = footprintTop + (footprintHeight - static_cast<int>(sprite.height)) / 2;
    for (int row = 0; row < static_cast<int>(sprite.height); ++row) {
        for (int column = 0; column < static_cast<int>(sprite.width); ++column) {
            const auto pixel = sprite.pixels[static_cast<std::size_t>(row) * sprite.width + column];
            if (pixel.alpha != 0) {
                paintSceneryPixel(image, left + column, top + row, pixel);
            }
        }
    }
}

ClassicMinimapMap allocateMap(std::span<const eld::world::Region* const> regions) {
    if (regions.empty()) {
        return {};
    }
    int west = regions.front()->origin().x;
    int south = regions.front()->origin().y;
    int east = west;
    int north = south;
    for (const auto* region : regions) {
        const auto& terrain = *region;
        west = std::min(west, terrain.origin().x);
        south = std::min(south, terrain.origin().y);
        east = std::max(east, terrain.origin().x + static_cast<int>(terrain.width()));
        north = std::max(north, terrain.origin().y + static_cast<int>(terrain.height()));
    }

    // WorldStreamer keeps a three-by-three neighborhood around its current region.
    constexpr int MaxTiles = 3 * eld::world::World::RegionSize;
    if (east - west > MaxTiles || north - south > MaxTiles) {
        return {};
    }

    const auto width = static_cast<std::uint16_t>((east - west) * TilePixels);
    const auto height = static_cast<std::uint16_t>((north - south) * TilePixels);
    return {{west, south}, {width, height, std::vector<Rgba>(width * height)}, {}};
}

} // namespace

ClassicMinimapMap buildClassicMinimapMap(
    const eld::world::World& world, int effectivePlane,
    const eld::floor::FloorStore& floors, const eld::assets::image::TextureStore& textures,
    const eld::assets::image::SpriteStore& sprites,
    std::span<const ClassicMinimapSceneryOverride> overrides) {
    std::vector<const eld::world::Region*> regions;
    for (const auto id : world.loadedRegionIds()) {
        regions.push_back(world.region(id));
    }

    auto map = allocateMap(regions);
    if (map.image.pixels.empty()) {
        return map;
    }

    FloorColours colours(floors, textures);
    for (const auto* region : regions) {
        paintTerrain(map, *region, effectivePlane, colours);
    }

    const auto sceneCount = sprites.countFrames(SceneSprites);
    const auto functionCount = sprites.countFrames(FunctionSprites);
    for (const auto* region : regions) {
        for (std::size_t index = 0; index < region->locations().size(); ++index) {
            const auto& location = region->location(index);
            if (location.tile.plane != effectivePlane) {
                continue;
            }
            const auto replacement = std::ranges::find_if(overrides, [&](const auto& entry) {
                return entry.regionId == region->id && entry.locationIndex == index;
            });
            const auto& definition = replacement == overrides.end() ? location.definition : replacement->definition;
            if (!definition) {
                continue;
            }
            const auto corner = tileCorner(map, location.tile.x, location.tile.y);
            if (definition->mapSceneId && *definition->mapSceneId < sceneCount) {
                const auto sprite = SpriteBuilder{}.build(*sprites.read(SceneSprites), *definition->mapSceneId);
                stampSceneSprite(map.image, corner, location, sprite);
            } else {
                paintWall(map.image, corner, location);
            }
            if (definition->mapFunctionId && *definition->mapFunctionId < functionCount
                && covered(map.image, corner.x + TilePixels / 2, corner.y + TilePixels / 2)) {
                map.icons.push_back({location.tile, *definition->mapFunctionId});
            }
        }
    }
    return map;
}

}
