#include "WorldStreamer.h"

#include <exception>
#include <utility>


namespace eld::runtime::map
{

    WorldStreamer::WorldStreamer(
        eld::world::World& world,
        const eld::region::RegionStore& maps,
        const eld::location::LocationStore& locations,
        eld::world::SpawnSource source, eld::world::TerrainSource terrainSource
    )
        : world_(world), maps_(maps), loader_(maps, locations),
          source_(std::move(source)), terrainSource_(std::move(terrainSource))
    {
    }


    WorldStreamingResult
    WorldStreamer::update(
        const eld::world::TilePosition& player
    )
    {
        WorldStreamingResult
            result;


        result.plan =
            world_.updateStreaming(
                player
            );


        // Load first so the incoming streaming window exists
        // before anything from the previous window disappears.
        for (
            const auto id :
            result.plan.toLoad
        ) {
            if (!maps_.contains(id)) {
                continue;
            }
            try {
                const auto& data = terrainSource_ ? terrainSource_(id) : maps_.read(id);
                world_.insertRegion(loader_.load(data, source_, terrainSource_));


                result.loaded.push_back(
                    id
                );
            }
            catch (
                const std::exception& error
            ) {
                result.failures.push_back({
                    id,
                    error.what()
                });
            }
        }


        for (
            const auto id :
            result.plan.toUnload
        ) {
            if (
                world_.unloadRegion(
                    id
                )
            ) {
                result.unloaded.push_back(
                    id
                );
            }
        }


        return result;
    }

}
