#pragma once

#include <cstdint>

namespace eld::elserver
{
    class ElServerApp
    {
    public:
        int run(std::uint16_t port, bool demo, bool melee, bool skilling = false, bool combined = false);
    };
}
