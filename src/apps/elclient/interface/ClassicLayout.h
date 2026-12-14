#pragma once

#include <algorithm>
#include <cmath>
#include <optional>

namespace eld::client {

struct InterfacePoint {
    float x;
    float y;
};

struct InterfaceRect {
    int x;
    int y;
    int width;
    int height;

    bool contains(InterfacePoint point) const {
        return point.x >= x && point.y >= y &&
            point.x < x + width && point.y < y + height;
    }

    bool operator==(const InterfaceRect&) const = default;
};

struct ClassicLayout {
    static constexpr int Width = 765;
    static constexpr int Height = 503;
    static constexpr int MinimapWidth = 172;
    static constexpr int MinimapHeight = 156;

    InterfaceRect world{4, 4, 512, 334};
    InterfaceRect minimap{550, 4, MinimapWidth, MinimapHeight};
    InterfaceRect sidebar{553, 205, 190, 261};
    InterfaceRect chat{17, 357, 479, 96};
    InterfaceRect chatControls{0, 453, 496, 50};
    InterfaceRect skillsTab{569, 168, 31, 37};
    InterfaceRect inventoryTab{625, 168, 45, 35};
    InterfaceRect equipmentTab{670, 168, 28, 37};
};

class CanvasTransform {
public:
    void resize(int windowWidth, int windowHeight, int drawableWidth, int drawableHeight) {
        windowWidth_ = windowWidth;
        windowHeight_ = windowHeight;
        drawableWidth_ = drawableWidth;
        drawableHeight_ = drawableHeight;
        const float fit = std::min(static_cast<float>(drawableWidth) / ClassicLayout::Width,
                                   static_cast<float>(drawableHeight) / ClassicLayout::Height);
        // Use whole drawable pixels per logical pixel whenever the native canvas fits.
        scale_ = fit >= 1.0f ? std::floor(fit) : fit;
        originX_ = (drawableWidth - std::lround(ClassicLayout::Width * scale_)) / 2;
        originY_ = (drawableHeight - std::lround(ClassicLayout::Height * scale_)) / 2;
    }

    bool valid() const {
        return windowWidth_ > 0 && windowHeight_ > 0 && drawableWidth_ > 0 && drawableHeight_ > 0;
    }

    int drawableWidth() const { return drawableWidth_; }
    int drawableHeight() const { return drawableHeight_; }

    InterfaceRect drawable(InterfaceRect bounds) const {
        const int left = originX_ + std::lround(bounds.x * scale_);
        const int top = originY_ + std::lround(bounds.y * scale_);
        const int right = originX_ + std::lround((bounds.x + bounds.width) * scale_);
        const int bottom = originY_ + std::lround((bounds.y + bounds.height) * scale_);
        return {left, top, right - left, bottom - top};
    }

    InterfacePoint windowToDrawable(InterfacePoint point) const {
        return {point.x * drawableWidth_ / windowWidth_, point.y * drawableHeight_ / windowHeight_};
    }

    InterfacePoint drawableToCanvas(InterfacePoint point) const {
        return {(point.x - originX_) / scale_, (point.y - originY_) / scale_};
    }

    std::optional<InterfacePoint> viewportPixel(InterfaceRect viewport, InterfacePoint point) const {
        const auto bounds = drawable(viewport);
        if (!bounds.contains(point)) {
            return std::nullopt;
        }
        return InterfacePoint{point.x - bounds.x, point.y - bounds.y};
    }

private:
    int windowWidth_ = 0;
    int windowHeight_ = 0;
    int drawableWidth_ = 0;
    int drawableHeight_ = 0;
    int originX_ = 0;
    int originY_ = 0;
    float scale_ = 0.0f;
};

} // namespace eld::client
