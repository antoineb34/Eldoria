#include "inspection/AnimationInspector.h"
#include "animation/SequenceAssembler.h"
#include "graphics/animation/AnimationPlayer.h"

#include <algorithm>
#include <set>
#include <string>
#include <tuple>
#include <unordered_set>
#include <utility>

#include "animation/AnimationAction.h"

namespace eld::elforge {

namespace {

std::uint64_t
sequenceDurationMilliseconds(const eld::sequence::SequenceResource &sequence) {
  eld::graphics::AnimationPlayer player;

  player.setSequence(sequence);

  player.setLooping(false);

  player.pause();

  std::uint64_t total = 0;

  const std::size_t frameCount = player.frameCount();

  for (std::size_t index = 0; index < frameCount; ++index) {
    total += player.currentFrameDurationMilliseconds();

    if (index + 1 < frameCount) {
      player.stepForward();
    }
  }

  return total;
}

using eld::animation::presentation::AnimationAction;
using eld::animation::presentation::AnimationBinding;

struct SequenceArchiveUsage {
  std::size_t primary = 0;
  std::size_t secondary = 0;
  std::size_t totalReferences = 0;
};

SequenceArchiveUsage sequenceArchiveUsage(
    const eld::sequence::SequenceResource &sequence,
    const std::unordered_set<std::uint16_t> &animationFrameIds) {
  SequenceArchiveUsage usage;

  for (const eld::sequence::SequenceFrameReference &frame : sequence.data.frames) {
    ++usage.totalReferences;

    if (animationFrameIds.contains(frame.primaryFrameId)) {
      ++usage.primary;
    }

    if (frame.secondaryFrameId.has_value()) {
      ++usage.totalReferences;

      if (animationFrameIds.contains(*frame.secondaryFrameId)) {
        ++usage.secondary;
      }
    }
  }

  return usage;
}

std::optional<std::uint16_t>
cacheNpcSequenceForAction(const eld::npc::NpcDefinition &npc,
                          AnimationAction action) {
  switch (action) {
  case AnimationAction::Idle:
    return npc.idleAnimationId;
  case AnimationAction::Walk:
    return npc.walkAnimationId;
  case AnimationAction::TurnAround:
    return npc.turnAroundAnimationId;
  case AnimationAction::TurnLeft:
    return npc.turnLeftAnimationId;
  case AnimationAction::TurnRight:
    return npc.turnRightAnimationId;
  default:
    return std::nullopt;
  }
}

bool sequenceMatches(const std::unordered_set<std::uint16_t> &sequenceIds,
                     const std::optional<std::uint16_t> &sequenceId) {
  return sequenceId.has_value() && sequenceIds.contains(*sequenceId);
}

std::string usableName(const std::string &name) {
  return name == "null" ? std::string{} : name;
}

void addUse(std::vector<AnimationUse> &uses, AnimationUse use) {
  const auto duplicate =
      std::find_if(uses.begin(), uses.end(), [&](const AnimationUse &existing) {
        return existing.source == use.source &&
               existing.sourceId == use.sourceId && existing.role == use.role &&
               existing.sequenceId == use.sequenceId &&
               existing.viaSpotAnimationId == use.viaSpotAnimationId &&
               existing.provenance == use.provenance;
      });

  if (duplicate == uses.end()) {
    uses.push_back(std::move(use));
  }
}

void addNpcCacheUse(std::vector<AnimationUse> &uses,
                    const std::unordered_set<std::uint16_t> &sequenceIds,
                    std::uint16_t id, const eld::npc::NpcDefinition &npc,
                    const std::optional<std::uint16_t> &sequenceId,
                    const char *role) {
  if (!sequenceMatches(sequenceIds, sequenceId)) {
    return;
  }

  addUse(uses, AnimationUse{.source = "NPC",
                            .sourceId = id,
                            .sourceName = usableName(npc.name),
                            .role = role,
                            .sequenceId = *sequenceId,
                            .viaSpotAnimationId = std::nullopt,
                            .provenance = "cache"});
}

void addPresentationBindingUses(
    std::vector<AnimationUse> &uses,
    const std::unordered_set<std::uint16_t> &sequenceIds,
    const eld::spot_animation::SpotAnimationStore &spots,
    const std::string &source, std::uint16_t sourceId,
    const std::string &sourceName, const AnimationBinding &binding,
    const std::optional<std::uint16_t> &cacheSequence) {
  if (binding.sequenceId.has_value() &&
      sequenceIds.contains(*binding.sequenceId) &&
      binding.sequenceId != cacheSequence) {
    addUse(uses, AnimationUse{
                     .source = source,
                     .sourceId = sourceId,
                     .sourceName = sourceName,
                     .role = std::string(eld::animation::presentation::toString(
                         binding.action)),
                     .sequenceId = *binding.sequenceId,
                     .viaSpotAnimationId = std::nullopt,
                     .provenance = "eldoria_content"});
  }

  for (const eld::animation::presentation::AnimationEffectBinding &effect :
       binding.effects) {
    const auto spot = spots.find(effect.spotAnimationId);

    if (!spot || !sequenceMatches(sequenceIds, spot->sequenceId)) {
      continue;
    }

    addUse(uses, AnimationUse{
                     .source = source,
                     .sourceId = sourceId,
                     .sourceName = sourceName,
                     .role = std::string(eld::animation::presentation::toString(
                                 binding.action)) +
                             " effect",
                     .sequenceId = *spot->sequenceId,
                     .viaSpotAnimationId = effect.spotAnimationId,
                     .provenance = "eldoria_content"});
  }
}

} // namespace

AnimationInspector::AnimationInspector(
    const eld::animation::AnimationStore &animations,
    const eld::sequence::SequenceStore &sequences,
    const eld::graphics::SequenceAssembler &presentationSequences,
    const eld::npc::NpcStore &npcs,
    const eld::location::LocationStore &locations,
    const eld::spot_animation::SpotAnimationStore &spotAnimations,
    const eld::item::ItemStore &items,
    const eld::interface::WidgetStore &interfaces,
    const eld::animation::presentation::AnimationPresentationCatalog
        &presentation)
    : animations_(&animations), sequences_(&sequences),
      presentationSequences_(&presentationSequences), npcs_(&npcs),
      locations_(&locations), spotAnimations_(&spotAnimations), items_(&items),
      interfaces_(&interfaces), presentation_(&presentation) {}

AnimationInspection
AnimationInspector::inspect(std::uint16_t animationId) const {
  AnimationInspection info;
  info.animation = animations_->data(animationId);

  std::unordered_set<std::uint16_t> animationFrameIds;
  animationFrameIds.reserve(info.animation.frames.size());

  for (const eld::animation::AnimationFrameData &frame :
       info.animation.frames) {
    animationFrameIds.insert(frame.id);
  }

  std::unordered_set<std::uint16_t> referencedSequenceIds;

  for (const auto id : sequences_->listIds()) {
    const auto sequence = presentationSequences_->read(id);
    const SequenceArchiveUsage usage =
        sequenceArchiveUsage(sequence, animationFrameIds);

    if (usage.primary == 0 && usage.secondary == 0) {
      continue;
    }

    referencedSequenceIds.insert(id);

    info.sequences.push_back(
        {.sequenceId = id,
         .matchingPrimaryFrames = usage.primary,
         .matchingSecondaryFrames = usage.secondary,
         .totalFrameReferences = usage.totalReferences,
         .durationMilliseconds = sequenceDurationMilliseconds(sequence)});
  }

  for (const auto id : npcs_->listIds()) {
    const auto npcOwner = npcs_->read(id);
    const eld::npc::NpcDefinition &npc = *npcOwner;
    addNpcCacheUse(info.uses, referencedSequenceIds, id, npc, npc.idleAnimationId,
                   "Idle");

    addNpcCacheUse(info.uses, referencedSequenceIds, id, npc, npc.walkAnimationId,
                   "Walk");

    addNpcCacheUse(info.uses, referencedSequenceIds, id, npc,
                   npc.turnAroundAnimationId, "Turn around");

    addNpcCacheUse(info.uses, referencedSequenceIds, id, npc,
                   npc.turnLeftAnimationId, "Turn left");

    addNpcCacheUse(info.uses, referencedSequenceIds, id, npc,
                   npc.turnRightAnimationId, "Turn right");

    const eld::animation::presentation::NpcAnimationProfile profile =
        presentation_->resolveNpc(id, npc);

    for (const AnimationBinding &binding : profile.bindings) {
      addPresentationBindingUses(
          info.uses, referencedSequenceIds, *spotAnimations_, "NPC", id,
          usableName(npc.name), binding,
          cacheNpcSequenceForAction(npc, binding.action));
    }
  }

  for (const auto id : locations_->listIds()) {
    const auto locationOwner = locations_->read(id);
    const eld::location::LocationDefinition &location = *locationOwner;
    if (!sequenceMatches(referencedSequenceIds, location.animationId)) {
      continue;
    }

    addUse(info.uses, AnimationUse{.source = "Location",
                                   .sourceId = id,
                                   .sourceName = usableName(location.name),
                                   .role = "Animation",
                                   .sequenceId = *location.animationId,
                                   .viaSpotAnimationId = std::nullopt,
                                   .provenance = "cache"});
  }

  for (const auto id : spotAnimations_->listIds()) {
    const eld::spot_animation::SpotAnimationDefinition spot =
        *spotAnimations_->read(id);
    if (!sequenceMatches(referencedSequenceIds, spot.sequenceId)) {
      continue;
    }

    addUse(info.uses, AnimationUse{.source = "SpotAnim",
                                   .sourceId = id,
                                   .sourceName = {},
                                   .role = "Animation",
                                   .sequenceId = *spot.sequenceId,
                                   .viaSpotAnimationId = std::nullopt,
                                   .provenance = "cache"});
  }

  for (const auto id : interfaces_->listIds()) {
    const auto widgetOwner = interfaces_->read(id);
    const auto& widget = *widgetOwner;
    if (sequenceMatches(referencedSequenceIds, widget.animationId)) {
      addUse(info.uses, AnimationUse{.source = "Interface",
                                     .sourceId = widget.id,
                                     .sourceName = {},
                                     .role = "Animation",
                                     .sequenceId = *widget.animationId,
                                     .viaSpotAnimationId = std::nullopt,
                                     .provenance = "cache"});
    }

    if (sequenceMatches(referencedSequenceIds, widget.secondaryAnimationId)) {
      addUse(info.uses, AnimationUse{.source = "Interface",
                                     .sourceId = widget.id,
                                     .sourceName = {},
                                     .role = "Secondary animation",
                                     .sequenceId = *widget.secondaryAnimationId,
                                     .viaSpotAnimationId = std::nullopt,
                                     .provenance = "cache"});
    }
  }

  for (const auto id : items_->listIds()) {
    const eld::item::ItemDefinition item = *items_->read(id);
    const eld::animation::presentation::ItemAnimationProfile profile =
        presentation_->resolveItem(id, item);

    for (const AnimationBinding &binding : profile.bindings) {
      addPresentationBindingUses(info.uses, referencedSequenceIds,
                                 *spotAnimations_, "Item", id,
                                 usableName(item.name), binding, std::nullopt);
    }
  }

  std::sort(info.sequences.begin(), info.sequences.end(),
            [](const AnimationSequenceReference &left,
               const AnimationSequenceReference &right) {
              return left.sequenceId < right.sequenceId;
            });

  std::sort(info.uses.begin(), info.uses.end(),
            [](const AnimationUse &left, const AnimationUse &right) {
              return std::tie(left.source, left.sourceId, left.role,
                              left.sequenceId, left.provenance) <
                     std::tie(right.source, right.sourceId, right.role,
                              right.sequenceId, right.provenance);
            });

  return info;
}

std::vector<std::uint16_t> AnimationInspector::listIds() const {
  return animations_->listIds();
}

} // namespace eld::elforge
