#pragma once

#include <cstdint>
#include <optional>

namespace eld::render {

enum class TextureFilter : std::uint8_t {
    Nearest,
    Linear
};

enum class MipmapFilter : std::uint8_t {
    None,
    Nearest,
    Linear
};

enum class TextureAddressMode : std::uint8_t {
    Repeat,
    Clamp
};

struct Sampler {
    TextureFilter filter =
        TextureFilter::Nearest;

    TextureAddressMode addressU =
        TextureAddressMode::Repeat;

    TextureAddressMode addressV =
        TextureAddressMode::Repeat;

    // The existing filter controls magnification and is also
    // the default minification filter for native materials.
    std::optional<TextureFilter> minification;
    MipmapFilter mipmap = MipmapFilter::None;

    TextureFilter minificationFilter() const {
        return minification.value_or(filter);
    }

    bool operator==(const Sampler&) const = default;
};

}
