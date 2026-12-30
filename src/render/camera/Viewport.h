#pragma once
#include <cstdint>

namespace eld::render
{
    // The size of a full target in framebuffer pixels.
    struct Viewport
    {
        std::uint32_t width{};
        std::uint32_t height{};
        bool empty() const { return width == 0 || height == 0; }
    };
}
