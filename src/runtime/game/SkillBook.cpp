#include "SkillBook.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace eld::game
{
    namespace
    {
        const auto ExperienceByLevel = [] {
            std::array<Experience, SkillBook::MaximumLevel> thresholds{};
            std::uint32_t points = 0;
            for (std::size_t level = 1; level < thresholds.size(); ++level) {
                points += static_cast<std::uint32_t>(std::floor(
                    level + 300 * std::exp2(static_cast<double>(level) / 7)));
                thresholds[level] = (points / 4) * 10;
            }
            return thresholds;
        }();
    }

    SkillBook::SkillBook()
    {
        experience_[static_cast<std::size_t>(Skill::Hitpoints)] = ExperienceByLevel[9];
    }

    Experience SkillBook::experience(Skill skill) const
    {
        return experience_.at(static_cast<std::size_t>(skill));
    }

    std::uint8_t SkillBook::level(Skill skill) const
    {
        return static_cast<std::uint8_t>(std::ranges::upper_bound(
            ExperienceByLevel, experience(skill)) - ExperienceByLevel.begin());
    }

    void SkillBook::addExperience(Skill skill, Experience amount)
    {
        auto& current = experience_.at(static_cast<std::size_t>(skill));
        current += std::min(amount, MaximumExperience - current);
    }

    std::uint8_t SkillBook::woodcuttingLevel() const noexcept
    {
        return level(Skill::Woodcutting);
    }

    void SkillBook::addWoodcuttingExperience(Experience experience) noexcept
    {
        addExperience(Skill::Woodcutting, experience);
    }
}
