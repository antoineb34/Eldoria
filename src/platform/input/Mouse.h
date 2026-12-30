#pragma once

#include "Button.h"
#include <array>
#include <cstddef>
#include <cstdint>

namespace eld::platform
{
    enum class MouseButton { Left, Middle, Right, Back, Forward, Count };

    struct Point
    {
        float x = 0;
        float y = 0;
        void add(Point p) { x += p.x; y += p.y; }
    };

    struct PointerButton : ButtonState
    {
        Point pressPosition{-1, -1};
        Point releasePosition{-1, -1};
        Point dragDelta{}; // Motion this frame while held, even on the release frame.
        float dragDistance = 0; // Furthest excursion since the latest press.
        bool doubleClicked = false;
        bool tripleClicked = false;
        bool cancelled = false;
    };

    class Mouse
    {
    public:
        Point position() const { return position_; }
        Point delta() const { return delta_; }
        Point scroll() const { return scroll_; }
        bool inside() const { return inside_; }
        const PointerButton& button(MouseButton b) const
        {
            return buttons_.at(static_cast<std::size_t>(b));
        }
        bool down(MouseButton b) const { return button(b).down; }
        bool pressed(MouseButton b) const { return button(b).pressed; }
        bool released(MouseButton b) const { return button(b).released; }
        bool doubleClicked(MouseButton b) const { return button(b).doubleClicked; }
        bool tripleClicked(MouseButton b) const { return button(b).tripleClicked; }
        bool dragging(MouseButton b, float threshold = 4.0f) const
        {
            return down(b) && button(b).dragDistance >= threshold;
        }

    private:
        friend struct Input;
        std::array<PointerButton, static_cast<std::size_t>(MouseButton::Count)> buttons_{};
        Point position_{-1, -1};
        Point delta_;
        Point scroll_;
        bool inside_ = false;
    };
}
