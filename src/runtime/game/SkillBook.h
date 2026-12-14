#pragma once

#include <cstdint>

namespace eld::game
{
    // Experience is stored in tenths of an XP.
    using Experience = std::uint32_t;

    class SkillBook
    {
    public:
        static constexpr Experience MaximumExperience = 2'000'000'000;
        static constexpr std::uint8_t MaximumLevel = 99;

        Experience woodcuttingExperience() const noexcept { return woodcuttingExperience_; }
        std::uint8_t woodcuttingLevel() const noexcept;
        void addWoodcuttingExperience(Experience experience) noexcept;

    private:
        Experience woodcuttingExperience_ = 0;
    };
}
