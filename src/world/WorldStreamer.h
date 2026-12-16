#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "world/region/RegionLoader.h"
#include "world/Position.h"
#include "world/World.h"


namespace eld::world
{

    struct WorldStreamingFailure
    {
        std::uint16_t regionId = 0;
        std::string message;
    };


    struct WorldStreamingResult
    {
        eld::world::WorldStreamingUpdate
            plan;

        std::vector<std::uint16_t>
            loaded;

        std::vector<std::uint16_t>
            unloaded;

        std::vector<WorldStreamingFailure>
            failures;
    };


    class WorldStreamer
    {
    public:
        WorldStreamer(
            eld::world::World& world,
            const eld::assets::region::RegionStore& maps,
            const eld::location::LocationStore& locations,
            eld::world::SpawnSource source = {},
            eld::world::TerrainSource terrainSource = {}
        );


        WorldStreamingResult update(
            const eld::world::TilePosition& player
        );


    private:
        eld::world::World&
            world_;

        const eld::assets::region::RegionStore& maps_;
        eld::world::RegionLoader loader_;
        eld::world::SpawnSource source_;
        eld::world::TerrainSource terrainSource_;
    };

}
