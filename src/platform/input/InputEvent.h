#pragma once

#include "Keyboard.h"
#include "Mouse.h"
#include "TextInput.h"
#include <variant>

namespace eld::platform
{
    struct KeyEvent
    {
        Key physical;
        SDL_Keycode logical;
        bool down;
        bool repeat;
    };

    struct PointerEvent
    {
        MouseButton button;
        Point position;
        bool down;
        std::uint8_t clicks;
    };

    struct Motion { Point position; Point delta; };
    struct Scroll { Point position; Point delta; };
    struct TextCommit { std::string text; };

    struct Drop
    {
        enum class Kind { Begin, Position, File, Text, Complete };
        Kind kind;
        Point position;
        std::string data;
    };

    enum class WindowEvent { FocusGained, FocusLost, Enter, Leave, Minimized, Restored };

    struct InputEvent
    {
        std::uint64_t timestamp;
        Modifiers modifiers;
        std::variant<KeyEvent, PointerEvent, Motion, Scroll, TextCommit,
                     Composition, Drop, WindowEvent> data;
    };
}
