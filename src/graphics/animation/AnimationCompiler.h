#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

#include "animation/FrameSet.h"
#include "model/ModelCompiler.h"

namespace eld::graphics {

enum class AnimationCompileErrorKind { Binding, Track, Timing, NativeLimit };

class AnimationCompileError : public std::invalid_argument {
public:
    AnimationCompileError(AnimationCompileErrorKind kind, const std::string& message)
        : std::invalid_argument(message), kind_(kind) {}

    AnimationCompileErrorKind kind() const noexcept { return kind_; }

private:
    AnimationCompileErrorKind kind_;
};

struct CompiledAnimation {
    // Frame IDs are local ordinals until explicit publication assigns global IDs.
    assets::animation::FrameSet frameSet;
    std::vector<std::uint16_t> frameDurations;
};

class AnimationCompiler {
public:
    CompiledAnimation compile(const ModelDocument& document, model::Id clip,
                              const assets::model::Model& binding, const ModelCompileOptions& options = {}) const;
};

}
