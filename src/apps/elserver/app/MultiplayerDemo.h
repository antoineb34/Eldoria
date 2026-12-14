#pragma once

#include <vector>

#include "world/World.h"

namespace eld::elserver
{
    // Adds the server-only correction fixture and chooses nearby launch spawns.
    void prepareMultiplayerDemo(eld::world::World& world,
                                std::vector<eld::world::TilePosition>& spawns);
}
