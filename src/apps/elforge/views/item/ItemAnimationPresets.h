#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "apps/content/animation/AnimationPresentation.h"

namespace eld::item {
struct ItemDefinition;
}

namespace eld::elforge {

class ItemAnimationPresets {
public:
  static std::vector<eld::animation::presentation::AnimationBinding>
  actions(const eld::item::ItemDefinition &definition);

  static std::optional<std::uint16_t>
  defendSequence(const eld::item::ItemDefinition &definition);
};

} // namespace eld::elforge
