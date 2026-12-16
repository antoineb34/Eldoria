#include "animation/AnimationPlayer.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace eld::graphics {
namespace {

double playbackPosition(const Animation& animation, double elapsed, bool looping) {
    const auto end = static_cast<double>(animation.duration());
    if (!looping || elapsed < end || end == 0) {
        return elapsed;
    }
    const auto start = static_cast<double>(animation.frameStart(animation.loopStart()));
    return start + std::fmod(elapsed - start, end - start);
}

}

AnimationSample AnimationPlayer::sample(const Animation& animation, double elapsedMilliseconds, bool looping) {
    if (!std::isfinite(elapsedMilliseconds)) {
        throw std::invalid_argument("Animation time must be finite");
    }
    if (animation.frames.empty()) {
        return {0, true};
    }
    const auto elapsed = playbackPosition(animation, std::max(0.0, elapsedMilliseconds), looping);
    const auto next = std::ranges::upper_bound(animation.frames, elapsed, {}, &AnimationFrame::endMilliseconds);
    if (next == animation.frames.end()) {
        return {animation.frames.size() - 1, true};
    }
    return {static_cast<std::size_t>(next - animation.frames.begin()), false};
}

void AnimationPlayer::setAnimation(std::shared_ptr<const Animation> animation) {
    animation_ = std::move(animation);
    restart();
}

void AnimationPlayer::clear() {
    setAnimation(nullptr);
}

std::optional<eld::assets::animation::FrameReference> AnimationPlayer::currentFrame() const {
    if (frameCount() == 0) {
        return std::nullopt;
    }
    return animation_->frames[frameIndex()].primary;
}

std::size_t AnimationPlayer::frameIndex() const {
    return animation_ ? sample(*animation_, elapsedMilliseconds_, looping_).index : 0;
}

std::size_t AnimationPlayer::frameCount() const {
    return animation_ ? animation_->frames.size() : 0;
}

std::uint32_t AnimationPlayer::currentFrameDurationMilliseconds() const {
    if (frameCount() == 0) {
        return ClientCycleMilliseconds;
    }
    const auto index = frameIndex();
    return static_cast<std::uint32_t>(animation_->frames[index].endMilliseconds - animation_->frameStart(index));
}

bool AnimationPlayer::isComplete() const {
    return !animation_ || sample(*animation_, elapsedMilliseconds_, looping_).completed;
}

bool AnimationPlayer::update(std::uint64_t deltaMilliseconds) {
    if (!playing_ || frameCount() == 0) {
        return false;
    }
    const auto previous = frameIndex();
    const double elapsed = elapsedMilliseconds_ + static_cast<double>(deltaMilliseconds) * speed_;
    if (!looping_ && elapsed >= animation_->duration()) {
        elapsedMilliseconds_ = static_cast<double>(animation_->duration());
        pause();
        return previous != frameCount() - 1;
    }
    elapsedMilliseconds_ = playbackPosition(*animation_, elapsed, looping_);
    return elapsed >= animation_->frames[previous].endMilliseconds;
}

bool AnimationPlayer::stepForward() {
    if (frameCount() == 0) {
        return false;
    }
    const auto end = animation_->frames[frameIndex()].endMilliseconds;
    const auto next = sample(*animation_, static_cast<double>(end), looping_);
    if (next.completed) {
        elapsedMilliseconds_ = static_cast<double>(end);
        pause();
        return false;
    }
    seek(next.index);
    return true;
}

bool AnimationPlayer::stepBackward() {
    if (frameCount() == 0) {
        return false;
    }
    const auto index = frameIndex();
    seek(index == 0 ? frameCount() - 1 : index - 1);
    return true;
}

void AnimationPlayer::seek(std::size_t frame) {
    if (frameCount() != 0) {
        elapsedMilliseconds_ = static_cast<double>(animation_->frameStart(std::min(frame, frameCount() - 1)));
    }
}

void AnimationPlayer::setSpeed(float speed) {
    if (!std::isfinite(speed)) {
        throw std::invalid_argument("Animation speed must be finite");
    }
    speed_ = std::max(speed, 0.01f);
}

}
