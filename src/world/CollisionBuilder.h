#pragma once

#include <algorithm>

#include "CollisionMap.h"
#include "Location.h"
#include "Terrain.h"

namespace eld::world
{

    class CollisionBuilder
    {
    public:
        static CollisionMap build(
            const Terrain& terrain,
            const std::vector<Location>& locations
        )
        {
            CollisionMap collision(
                terrain.origin(),
                terrain.width(),
                terrain.height(),
                terrain.sourcePlaneCount()
            );


            // ------------------------------------------------
            // Terrain clipping.
            // ------------------------------------------------

            for (
                std::size_t sourcePlane = 0;
                sourcePlane <
                    terrain.sourcePlaneCount();
                ++sourcePlane
            ) {
                for (
                    std::size_t x = 0;
                    x < terrain.width();
                    ++x
                ) {
                    for (
                        std::size_t y = 0;
                        y < terrain.height();
                        ++y
                    ) {
                        const auto position =
                            terrain.layerPosition(
                                sourcePlane,
                                x,
                                y
                            );

                        if (
                            !terrain.contains(
                                position
                            )
                        ) {
                            continue;
                        }


                        const auto& tile =
                            terrain.tile(
                                position
                            );


                        if (!tile.flags.solid) {
                            continue;
                        }


                        collision.blockTile({
                            position.x,
                            position.y,
                            tile.scenePlane
                        });
                    }
                }
            }


            for (const auto& location : locations) {
                addLocation(collision, location);
            }
            return collision;
        }

        // Occupancy and wall edges drive both runtime clipping and editor previews.
        template<class BlockTile, class BlockEdge>
        static void visit(const Location& location, BlockTile blockTile, BlockEdge blockEdge)
        {
            if (!location.solid) {
                return;
            }
            constexpr int cardinal[4][2] = {{-1, 0}, {0, 1}, {1, 0}, {0, -1}};
            constexpr int diagonal[4][2] = {{-1, 1}, {1, 1}, {1, -1}, {-1, -1}};
            const int turn = quarterTurns(location.rotation) & 3;
            if (location.shape == 1 || location.shape == 3) {
                blockEdge(location.tile, diagonal[turn][0], diagonal[turn][1]);
            } else if (location.shape == 0 || location.shape == 2) {
                blockEdge(location.tile, cardinal[turn][0], cardinal[turn][1]);
                if (location.shape == 2) {
                    const auto& next = cardinal[(turn + 1) & 3];
                    blockEdge(location.tile, next[0], next[1]);
                }
            } else if (location.shape >= 9 && location.shape <= 21) {
                for (int dx = 0; dx < std::max(1, location.footprintWidth); ++dx) {
                    for (int dy = 0; dy < std::max(1, location.footprintLength); ++dy) {
                        blockTile(TilePosition{location.tile.x + dx, location.tile.y + dy, location.tile.plane});
                    }
                }
            }
        }

        static void addLocation(CollisionMap& collision, const Location& location)
        {
            visit(location,
                  [&](TilePosition tile) { collision.blockTile(tile); },
                  [&](TilePosition tile, int dx, int dy) { collision.blockEdge(tile, dx, dy); });
        }
    };
}
