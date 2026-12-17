#pragma once

#include <chrono>

namespace eld::app
{
    inline constexpr std::chrono::milliseconds ClassicGameplayTick{600};
    inline constexpr auto PlayerRunStep = ClassicGameplayTick / 2;
}
