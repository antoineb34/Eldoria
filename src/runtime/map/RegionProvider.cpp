#include "RegionProvider.h"

#include <utility>


namespace eld::runtime::map
{

    RegionProvider::RegionProvider(
        const eld::map::MapLoader& maps,
        const eld::location::LocationLoader& locations,
            SpawnSource source
    )
        : maps_(maps),
          locations_(locations),
          source_(std::move(source))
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
                locations_, source_
            );
    }

}
