#include "AnimationPlayer.h"

#include <algorithm>
#include <cmath>

namespace eld::graphics {
namespace {

using eld::world::AnimationLoop;

double playbackPosition(
    const eld::animation::AnimationData& animation, double elapsed, AnimationLoop loop
) {
    const auto end = static_cast<double>(animation.duration());
    if (elapsed < end || loop == AnimationLoop::Once || end == 0.0) {
        return elapsed;
    }
    const auto start = static_cast<double>(loop == AnimationLoop::Native
        ? animation.frameStart(animation.loopStart()) : 0);
    return start + std::fmod(elapsed - start, end - start);
}

}

AnimationSample AnimationPlayer::sample(
    const eld::animation::AnimationData& animation, double elapsedMilliseconds, AnimationLoop loop
) {
    if (animation.frames.empty()) {
        return {0, true};
    }
    const auto elapsed = playbackPosition(animation, elapsedMilliseconds, loop);
    const auto next = std::ranges::upper_bound(animation.frames, elapsed, {}, &eld::animation::AnimationFrame::endMilliseconds);
    if (next == animation.frames.end()) {
        return {animation.frames.size() - 1, true};
    }
    return {static_cast<std::size_t>(next - animation.frames.begin()), false};
}

std::size_t AnimationPlayer::frameIndex(const eld::world::AnimationState& state) {
    return state.definition ? sample(*state.definition, state.elapsedMilliseconds, state.loop).index : 0;
}

const eld::animation::Frame* AnimationPlayer::currentFrame(const eld::world::AnimationState& state) {
    if (!state.definition || state.definition->frames.empty()) {
        return nullptr;
    }
    return &state.definition->frames[frameIndex(state)].primary;
}

bool AnimationPlayer::advance(eld::world::AnimationState& state, std::uint64_t deltaMilliseconds) {
    if (!state.playing || !state.definition || state.definition->frames.empty()) {
        return false;
    }

    const auto& animation = *state.definition;
    const auto previous = frameIndex(state);
    const auto elapsed = state.elapsedMilliseconds + static_cast<double>(deltaMilliseconds) * state.speed;
    if (state.loop == AnimationLoop::Once && elapsed >= animation.duration()) {
        state.elapsedMilliseconds = static_cast<double>(animation.frameStart(animation.frames.size() - 1));
        state.playing = false;
        return previous != animation.frames.size() - 1;
    }

    state.elapsedMilliseconds = playbackPosition(animation, elapsed, state.loop);
    return elapsed >= animation.frames[previous].endMilliseconds;
}

bool AnimationPlayer::stepForward(eld::world::AnimationState& state) {
    if (!state.definition || state.definition->frames.empty()) {
        return false;
    }
    const auto& animation = *state.definition;
    const auto current = frameIndex(state);
    const auto next = sample(animation, static_cast<double>(animation.frames[current].endMilliseconds), state.loop);
    seek(state, next.index);
    if (next.completed) {
        state.playing = false;
    }
    return !next.completed;
}

bool AnimationPlayer::stepBackward(eld::world::AnimationState& state) {
    if (!state.definition || state.definition->frames.empty()) {
        return false;
    }
    const auto current = frameIndex(state);
    seek(state, current == 0 ? state.definition->frames.size() - 1 : current - 1);
    return true;
}

void AnimationPlayer::seek(eld::world::AnimationState& state, std::size_t index) {
    if (state.definition && !state.definition->frames.empty()) {
        const auto bounded = std::min(index, state.definition->frames.size() - 1);
        state.elapsedMilliseconds = static_cast<double>(state.definition->frameStart(bounded));
    }
}

}
