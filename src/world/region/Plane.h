#pragma once

#include <cstdint>
#include <utility>

#include "world/region/Terrain.h"

namespace eld::world {

class Plane {
public:
    std::uint8_t level() const { return level_; }
    const Terrain& terrain() const { return terrain_; }

private:
    friend class Region;

    Plane(std::uint8_t level, Terrain terrain) : level_(level), terrain_(std::move(terrain)) {}

    std::uint8_t level_;
    Terrain terrain_;
};

}
