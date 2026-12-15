#pragma once

#include <memory>
#include <utility>

namespace eld::animation { struct AnimationData; }

namespace eld::world {

enum class AnimationLoop { Once, Full, Native };

struct AnimationState {
    std::shared_ptr<const eld::animation::AnimationData> definition;
    double elapsedMilliseconds = 0.0;
    AnimationLoop loop = AnimationLoop::Native;
    bool playing = true;
    float speed = 1.0f;

    void select(std::shared_ptr<const eld::animation::AnimationData> animation) {
        definition = std::move(animation);
        restart();
    }

    void restart() { elapsedMilliseconds = 0.0; }
};

}
