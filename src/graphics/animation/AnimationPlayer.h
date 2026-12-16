#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

#include "animation/AnimationBuilder.h"

namespace eld::graphics {

struct AnimationSample {
    std::size_t index;
    bool completed;
    double milliseconds = 0;
};

class AnimationPlayer {
public:
    static constexpr auto ClientCycleMilliseconds = AnimationBuilder::ClientCycleMilliseconds;

    static AnimationSample sample(const Animation& animation, double elapsedMilliseconds, bool looping);

    void setAnimation(std::shared_ptr<const Animation> animation);
    void clear();
    const std::shared_ptr<const Animation>& animation() const { return animation_; }
    std::optional<eld::assets::animation::FrameReference> currentFrame() const;
    std::size_t frameIndex() const;
    std::size_t frameCount() const;
    double sampleMilliseconds() const;
    std::uint32_t currentFrameDurationMilliseconds() const;
    bool isComplete() const;

    bool update(std::uint64_t deltaMilliseconds);
    bool stepForward();
    bool stepBackward();
    void seek(std::size_t frame);
    void seekMilliseconds(double time);

    void play() { playing_ = true; }
    void pause() { playing_ = false; }
    void setPlaying(bool playing) { playing_ = playing; }
    void restart() { elapsedMilliseconds_ = 0; }
    bool isPlaying() const { return playing_; }

    void setLooping(bool looping) { looping_ = looping; }
    bool isLooping() const { return looping_; }
    bool looping() const { return looping_; }

    void setSpeed(float speed);
    float speed() const { return speed_; }

private:
    std::shared_ptr<const Animation> animation_;
    double elapsedMilliseconds_ = 0;
    bool playing_ = true;
    bool looping_ = true;
    float speed_ = 1.0f;
};

}
