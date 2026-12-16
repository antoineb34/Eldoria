#include "capture/WorldDiagnostics.h"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>

namespace eld::forge {

WorldDiagnostics worldDiagnostics(const world::World& world, std::uint16_t id, int sourcePlane, int movementPlane) {
    const auto* region = world.region(id);
    if (!region || sourcePlane < 0 || sourcePlane > 3 || movementPlane < 0 || movementPlane > 3) {
        throw std::invalid_argument("Invalid diagnostic region or plane");
    }
    constexpr int Side = 64;
    constexpr int Scale = 4;
    constexpr auto Size = Side * Scale;
    const auto makeImage = [] { return graphics::RgbaImage{Size,Size,std::vector<graphics::Rgba>(Size*Size)}; };
    WorldDiagnostics result{makeImage(),makeImage(),makeImage(),makeImage(),
                            std::numeric_limits<float>::infinity(),-std::numeric_limits<float>::infinity()};
    const auto origin = region->origin();
    std::array<float,Side*Side> heights{};
    std::array<bool,Side*Side> occupied{};
    for (const auto loaded : world.loadedRegionIds()) {
        for (const auto& loc : world.region(loaded)->locations()) {
            if (loc.sourcePlane != sourcePlane) continue;
            for (int x=std::max(loc.tile.x,origin.x); x<std::min(loc.tile.x+loc.footprintWidth,origin.x+Side); ++x) {
                for (int y=std::max(loc.tile.y,origin.y); y<std::min(loc.tile.y+loc.footprintLength,origin.y+Side); ++y) {
                    occupied[(y-origin.y)*Side+x-origin.x] = true;
                }
            }
        }
    }
    for (int y=0; y<Side; ++y) {
        for (int x=0; x<Side; ++x) {
            const auto height = region->heightAt({origin.x+x,origin.y+y,sourcePlane},{.5f,.5f});
            heights[y*Side+x] = height;
            result.minElevation = std::min(result.minElevation,height);
            result.maxElevation = std::max(result.maxElevation,height);
        }
    }
    for (int y=0; y<Side; ++y) {
        for (int x=0; x<Side; ++x) {
            const world::TilePosition movement{origin.x+x,origin.y+y,movementPlane};
            const auto& tile = region->tile({movement.x,movement.y,sourcePlane});
            const auto floorValue = [](const auto& floor) { return static_cast<std::uint8_t>(floor ? *floor+1 : 0); };
            const auto shade = static_cast<std::uint8_t>(255*(heights[y*Side+x]-result.minElevation)/
                std::max(.0001f,result.maxElevation-result.minElevation));
            const bool blocked = region->collision.blocked(movement);
            const auto move = [&](int dx,int dy) { return world.canMove(movement,{movement.x+dx,movement.y+dy,movementPlane}); };
            const std::array edges{move(-1,0),move(1,0),move(0,-1),move(0,1)};
            for (int dy=0; dy<Scale; ++dy) {
                for (int dx=0; dx<Scale; ++dx) {
                    const auto i = (Size-1-(y*Scale+dy))*Size+x*Scale+dx;
                    const bool stopped = (dx==0&&!edges[0]) || (dx==Scale-1&&!edges[1]) ||
                                         (dy==0&&!edges[2]) || (dy==Scale-1&&!edges[3]);
                    result.elevation.pixels[i] = {shade,shade,shade,255};
                    result.surfaces.pixels[i] = {floorValue(tile.surface.underlay),floorValue(tile.surface.overlay),tile.scenePlane,255};
                    result.collision.pixels[i] = blocked ? graphics::Rgba{192,55,48,255} :
                        stopped ? graphics::Rgba{230,179,53,255} : graphics::Rgba{53,155,113,255};
                    result.footprints.pixels[i] = occupied[y*Side+x] ? graphics::Rgba{62,154,239,255} :
                        graphics::Rgba{20,27,36,255};
                }
            }
        }
    }
    return result;
}

}
