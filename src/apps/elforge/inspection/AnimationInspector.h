#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "animation/FrameSet.h"
#include "animation/FrameStore.h"
#include "graphics/animation/AnimationLibrary.h"
#include "apps/content/animation/AnimationPresentationCatalog.h"
#include "widget/WidgetStore.h"
#include "definition/item/ItemStore.h"
#include "definition/location/LocationStore.h"
#include "definition/npc/NpcStore.h"
#include "definition/sequence/SequenceStore.h"
#include "definition/spot_animation/SpotAnimationStore.h"

namespace eld::graphics { class AnimationLibrary; }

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
  std::uint16_t fileId = 0;
  std::shared_ptr<const eld::assets::animation::FrameSet> animation;
  std::vector<AnimationSequenceReference> sequences;
  std::vector<AnimationUse> uses;
};

class AnimationInspector {
public:
  AnimationInspector(
      const eld::assets::animation::FrameStore &animations,
      const eld::sequence::SequenceStore &sequences,
      eld::graphics::AnimationLibrary &library,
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
  const eld::assets::animation::FrameStore *animations_ = nullptr;
  const eld::sequence::SequenceStore *sequences_ = nullptr;
  eld::graphics::AnimationLibrary *library_ = nullptr;
  const eld::npc::NpcStore *npcs_ = nullptr;
  const eld::location::LocationStore *locations_ = nullptr;
  const eld::spot_animation::SpotAnimationStore *spotAnimations_ = nullptr;
  const eld::item::ItemStore *items_ = nullptr;
  const eld::interface::WidgetStore *interfaces_ = nullptr;
  const eld::animation::presentation::AnimationPresentationCatalog
      *presentation_ = nullptr;
};

} // namespace eld::elforge
