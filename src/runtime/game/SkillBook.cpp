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

    std::uint8_t SkillBook::woodcuttingLevel() const noexcept
    {
        return static_cast<std::uint8_t>(std::ranges::upper_bound(
            ExperienceByLevel, woodcuttingExperience_) - ExperienceByLevel.begin());
    }

    void SkillBook::addWoodcuttingExperience(Experience experience) noexcept
    {
        woodcuttingExperience_ += std::min(experience, MaximumExperience - woodcuttingExperience_);
    }
}
