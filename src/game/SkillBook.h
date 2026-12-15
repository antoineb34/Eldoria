#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace eld::game
{
    // Experience is stored in tenths of an XP.
    using Experience = std::uint32_t;
    enum class Skill : std::uint8_t { Woodcutting, Attack, Strength, Defence, Hitpoints, Mining, Firemaking, Count };

    class SkillBook
    {
    public:
        static constexpr Experience MaximumExperience = 2'000'000'000;
        static constexpr std::uint8_t MaximumLevel = 99;

        SkillBook();
        Experience experience(Skill skill) const;
        std::uint8_t level(Skill skill) const;
        void addExperience(Skill skill, Experience experience);

        Experience woodcuttingExperience() const noexcept { return experience_[0]; }
        std::uint8_t woodcuttingLevel() const noexcept;
        void addWoodcuttingExperience(Experience experience) noexcept;

    private:
        std::array<Experience, static_cast<std::size_t>(Skill::Count)> experience_{};
    };
}
