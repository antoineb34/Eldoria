#pragma once

#include <optional>
#include <stdexcept>
#include "world/Position.h"

namespace eld::elforge {

// Play Here is explicit. Regular Play uses the custom coordinates if
// enabled, otherwise the current map selection. Never silently launch the
// project's default location while the operator is looking at a map.
inline std::optional<world::TilePosition> choosePlaytestSpawn(
    std::optional<world::TilePosition> playHere,
    std::optional<world::TilePosition> custom,
    std::optional<world::TilePosition> selected,
    bool viewingMap)
{
    if (playHere) return playHere;
    if (custom) return custom;
    if (viewingMap) {
        if (!selected) throw std::runtime_error("Select a tile on the map or enable Custom spawn before playing.");
        return selected;
    }
    return std::nullopt;
}

}
