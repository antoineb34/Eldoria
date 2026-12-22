#pragma once

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <utility>

#include "image/RgbaImage.h"

namespace eld::elforge {

// Coordinates are relative to the viewport render target. Both SDL and
// pointer picking use this exact transform, including cropped zoom levels.
struct ImageCanvasView {
    float left = 0, top = 0, scale = 1;
    bool grid = false;
    std::shared_ptr<const graphics::RgbaImage> preview;

    static float fit(int areaWidth, int areaHeight, unsigned width, unsigned height) {
        const float ratio = std::min(float(areaWidth)/width, float(areaHeight)/height);
        return ratio >= 1 ? std::floor(ratio) : ratio;
    }

    void place(float areaWidth, float areaHeight, unsigned width, unsigned height, float zoom,
               float& panX, float& panY) {
        scale=zoom;
        const float overflowX=std::max(0.f,(width*scale-areaWidth)*.5f);
        const float overflowY=std::max(0.f,(height*scale-areaHeight)*.5f);
        panX=std::clamp(panX,-overflowX,overflowX);
        panY=std::clamp(panY,-overflowY,overflowY);
        left=(areaWidth-width*scale)*.5f+panX;
        top=(areaHeight-height*scale)*.5f+panY;
    }

    std::optional<std::pair<unsigned,unsigned>> pixel(float x, float y,
                                                     unsigned width, unsigned height) const {
        const float u=(x-left)/scale, v=(y-top)/scale;
        if (!(u>=0 && v>=0 && u<width && v<height)) return std::nullopt;
        return std::pair{static_cast<unsigned>(u),static_cast<unsigned>(v)};
    }
};

} // namespace eld::elforge
