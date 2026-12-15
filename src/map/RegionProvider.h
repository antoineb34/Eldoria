#pragma once

#include <cstdint>

#include "location/LocationLoader.h"
#include "region/RegionStore.h"
#include "RegionBuilder.h"
#include "world/Region.h"


namespace eld::runtime::map
{

    class RegionProvider
    {
    public:
        RegionProvider(
            const eld::region::RegionStore& maps,
            const eld::location::LocationLoader& locations,
            SpawnSource source = {},
            TerrainSource terrainSource = {}
        );


        bool contains(std::uint16_t regionId) const { return maps_.contains(regionId); }

        eld::world::Region load(
            std::uint16_t regionId
        ) const;


    private:
        const eld::region::RegionStore&
            maps_;

        const eld::location::LocationLoader&
            locations_;

        SpawnSource source_;
        TerrainSource terrainSource_;

        RegionBuilder
            builder_;
    };

}
