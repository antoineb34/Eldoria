#pragma once

#include "editor/DocumentPresentation.h"
#include "graphics/animation/AnimationPlayer.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>

namespace eld::elforge {

// Frame IDs are unique in a native set. Sequence rows can repeat a frame,
// so only a frame-set edit should relocate the cursor by ID.
inline void restoreNativePlayback(graphics::AnimationPlayer& player,
                                  std::shared_ptr<const graphics::Animation> animation,
                                  std::optional<DocumentPlayback> playback,
                                  int selectedFrame = -1) {
    if (!animation || animation->clip)
        throw std::invalid_argument("Choose a native frame set or sequence for this timeline.");
    player.setAnimation(std::move(animation));
    playback.value_or(DocumentPlayback{0, 1.f, true, false}).restore(player);
    if (!player.frameCount()) {
        player.pause();
        return;
    }
    if (selectedFrame < 0 || player.currentFrame()->frame().id == selectedFrame) return;
    const auto& frames = player.animation()->frames;
    const auto selected = std::ranges::find_if(frames, [selectedFrame](const auto& row) {
        return row.primary.frame().id == selectedFrame;
    });
    if (selected != frames.end())
        player.seek(static_cast<std::size_t>(selected - frames.begin()));
}

} // namespace eld::elforge
