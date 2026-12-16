#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace eld::graphics {

struct Rgba {
    std::uint8_t red = 0;
    std::uint8_t green = 0;
    std::uint8_t blue = 0;
    std::uint8_t alpha = 0;

    static Rgba fromBytes(const std::uint8_t* rgba) {
        return {rgba[0], rgba[1], rgba[2], rgba[3]};
    }

    bool operator==(const Rgba&) const = default;
};

struct RgbaImage {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<Rgba> pixels;

    bool operator==(const RgbaImage&) const = default;

    std::span<const std::uint8_t> bytes() const {
        static_assert(sizeof(Rgba) == 4);
        return {reinterpret_cast<const std::uint8_t*>(pixels.data()), pixels.size() * sizeof(Rgba)};
    }
};

}
