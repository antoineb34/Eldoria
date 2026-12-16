#pragma once

#include "graphics/image/RgbaImage.h"
#include <array>
#include <optional>
#include <nlohmann/json_fwd.hpp>

namespace eld::forge {

struct ImageComparison {
    graphics::RgbaImage sideBySide;
    graphics::RgbaImage difference;
    bool aligned = false;
    std::size_t compared = 0;
    std::size_t changed = 0;
    unsigned maximumChannelError = 0;
    double meanAbsoluteChannelError = 0;
    // Half-open top-left pixel bounds.
    std::optional<std::array<std::uint32_t,4>> changedBounds;
};

bool compatibleCaptures(const nlohmann::json& first, const nlohmann::json& second);
ImageComparison compareImages(const graphics::RgbaImage& first, const graphics::RgbaImage& second,
                              bool aligned, const graphics::RgbaImage* mask = nullptr);

}
