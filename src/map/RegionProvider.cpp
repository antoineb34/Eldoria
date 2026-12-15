#include "RegionProvider.h"

#include <utility>


namespace eld::runtime::map
{

    RegionProvider::RegionProvider(
        const eld::region::RegionStore& maps,
        const eld::location::LocationLoader& locations,
        SpawnSource source, TerrainSource terrainSource
    )
        : maps_(maps),
          locations_(locations),
          source_(std::move(source)),
          terrainSource_(std::move(terrainSource))
    {
    }


    eld::world::Region
    RegionProvider::load(
        std::uint16_t regionId
    ) const
    {
        return
            builder_.build(
                regionId,
                maps_,
                locations_, source_, nullptr, terrainSource_
            );
    }

}
