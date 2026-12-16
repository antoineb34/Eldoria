#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "animation/AnimationData.h"
#include "animation/AnimationStore.h"
#include "animation/AnimationPresentationCatalog.h"
#include "definition/widget/WidgetStore.h"
#include "definition/item/ItemStore.h"
#include "definition/location/LocationStore.h"
#include "definition/npc/NpcStore.h"
#include "definition/sequence/SequenceStore.h"
#include "definition/spot_animation/SpotAnimationStore.h"

namespace eld::graphics { class SequenceAssembler; }

namespace eld::elforge {

struct AnimationSequenceReference {
  std::uint16_t sequenceId = 0;
  std::size_t matchingPrimaryFrames = 0;
  std::size_t matchingSecondaryFrames = 0;
  std::size_t totalFrameReferences = 0;
  std::uint64_t durationMilliseconds = 0;
};

struct AnimationUse {
  std::string source;
  std::uint16_t sourceId = 0;
  std::string sourceName;
  std::string role;
  std::uint16_t sequenceId = 0;
  std::optional<std::uint16_t> viaSpotAnimationId;
  std::string provenance;
};

struct AnimationInspection {
  eld::animation::AnimationData animation;
  std::vector<AnimationSequenceReference> sequences;
  std::vector<AnimationUse> uses;
};

class AnimationInspector {
public:
  AnimationInspector(
      const eld::animation::AnimationStore &animations,
      const eld::sequence::SequenceStore &sequences,
      const eld::graphics::SequenceAssembler &presentationSequences,
      const eld::npc::NpcStore &npcs,
      const eld::location::LocationStore &locations,
      const eld::spot_animation::SpotAnimationStore &spotAnimations,
      const eld::item::ItemStore &items,
      const eld::interface::WidgetStore &interfaces,
      const eld::animation::presentation::AnimationPresentationCatalog
          &presentation);

  AnimationInspection inspect(std::uint16_t animationId) const;

  std::vector<std::uint16_t> listIds() const;

private:
  const eld::animation::AnimationStore *animations_ = nullptr;
  const eld::sequence::SequenceStore *sequences_ = nullptr;
  const eld::graphics::SequenceAssembler *presentationSequences_ = nullptr;
  const eld::npc::NpcStore *npcs_ = nullptr;
  const eld::location::LocationStore *locations_ = nullptr;
  const eld::spot_animation::SpotAnimationStore *spotAnimations_ = nullptr;
  const eld::item::ItemStore *items_ = nullptr;
  const eld::interface::WidgetStore *interfaces_ = nullptr;
  const eld::animation::presentation::AnimationPresentationCatalog
      *presentation_ = nullptr;
};

} // namespace eld::elforge
