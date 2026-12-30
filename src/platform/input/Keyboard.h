#pragma once

#include "Button.h"
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_scancode.h>
#include <array>
#include <cstddef>

namespace eld::platform
{
    // Named physical positions. Other SDL scancodes remain addressable via state().
    enum class Key : int
    {
        A = SDL_SCANCODE_A,
        B = SDL_SCANCODE_B,
        C = SDL_SCANCODE_C,
        D = SDL_SCANCODE_D,
        E = SDL_SCANCODE_E,
        F = SDL_SCANCODE_F,
        G = SDL_SCANCODE_G,
        H = SDL_SCANCODE_H,
        I = SDL_SCANCODE_I,
        J = SDL_SCANCODE_J,
        K = SDL_SCANCODE_K,
        L = SDL_SCANCODE_L,
        M = SDL_SCANCODE_M,
        N = SDL_SCANCODE_N,
        O = SDL_SCANCODE_O,
        P = SDL_SCANCODE_P,
        Q = SDL_SCANCODE_Q,
        R = SDL_SCANCODE_R,
        S = SDL_SCANCODE_S,
        T = SDL_SCANCODE_T,
        U = SDL_SCANCODE_U,
        V = SDL_SCANCODE_V,
        W = SDL_SCANCODE_W,
        X = SDL_SCANCODE_X,
        Y = SDL_SCANCODE_Y,
        Z = SDL_SCANCODE_Z,
        Digit0 = SDL_SCANCODE_0,
        Digit1 = SDL_SCANCODE_1,
        Digit2 = SDL_SCANCODE_2,
        Digit3 = SDL_SCANCODE_3,
        Digit4 = SDL_SCANCODE_4,
        Digit5 = SDL_SCANCODE_5,
        Digit6 = SDL_SCANCODE_6,
        Digit7 = SDL_SCANCODE_7,
        Digit8 = SDL_SCANCODE_8,
        Digit9 = SDL_SCANCODE_9,
        F1 = SDL_SCANCODE_F1,
        F2 = SDL_SCANCODE_F2,
        F3 = SDL_SCANCODE_F3,
        F4 = SDL_SCANCODE_F4,
        F5 = SDL_SCANCODE_F5,
        F6 = SDL_SCANCODE_F6,
        F7 = SDL_SCANCODE_F7,
        F8 = SDL_SCANCODE_F8,
        F9 = SDL_SCANCODE_F9,
        F10 = SDL_SCANCODE_F10,
        F11 = SDL_SCANCODE_F11,
        F12 = SDL_SCANCODE_F12,
        F13 = SDL_SCANCODE_F13,
        F14 = SDL_SCANCODE_F14,
        F15 = SDL_SCANCODE_F15,
        F16 = SDL_SCANCODE_F16,
        F17 = SDL_SCANCODE_F17,
        F18 = SDL_SCANCODE_F18,
        F19 = SDL_SCANCODE_F19,
        F20 = SDL_SCANCODE_F20,
        F21 = SDL_SCANCODE_F21,
        F22 = SDL_SCANCODE_F22,
        F23 = SDL_SCANCODE_F23,
        F24 = SDL_SCANCODE_F24,
        Left = SDL_SCANCODE_LEFT,
        Right = SDL_SCANCODE_RIGHT,
        Up = SDL_SCANCODE_UP,
        Down = SDL_SCANCODE_DOWN,
        Escape = SDL_SCANCODE_ESCAPE,
        Space = SDL_SCANCODE_SPACE,
        Tab = SDL_SCANCODE_TAB,
        Enter = SDL_SCANCODE_RETURN,
        Backspace = SDL_SCANCODE_BACKSPACE,
        Delete = SDL_SCANCODE_DELETE,
        Insert = SDL_SCANCODE_INSERT,
        Home = SDL_SCANCODE_HOME,
        End = SDL_SCANCODE_END,
        PageUp = SDL_SCANCODE_PAGEUP,
        PageDown = SDL_SCANCODE_PAGEDOWN,
        LeftCtrl = SDL_SCANCODE_LCTRL,
        RightCtrl = SDL_SCANCODE_RCTRL,
        LeftShift = SDL_SCANCODE_LSHIFT,
        RightShift = SDL_SCANCODE_RSHIFT,
        LeftAlt = SDL_SCANCODE_LALT,
        RightAlt = SDL_SCANCODE_RALT,
        LeftSuper = SDL_SCANCODE_LGUI,
        RightSuper = SDL_SCANCODE_RGUI,
        Minus = SDL_SCANCODE_MINUS,
        Equals = SDL_SCANCODE_EQUALS,
        LeftBracket = SDL_SCANCODE_LEFTBRACKET,
        RightBracket = SDL_SCANCODE_RIGHTBRACKET,
        Backslash = SDL_SCANCODE_BACKSLASH,
        Semicolon = SDL_SCANCODE_SEMICOLON,
        Apostrophe = SDL_SCANCODE_APOSTROPHE,
        Grave = SDL_SCANCODE_GRAVE,
        Comma = SDL_SCANCODE_COMMA,
        Period = SDL_SCANCODE_PERIOD,
        Slash = SDL_SCANCODE_SLASH,
        CapsLock = SDL_SCANCODE_CAPSLOCK,
        PrintScreen = SDL_SCANCODE_PRINTSCREEN,
        ScrollLock = SDL_SCANCODE_SCROLLLOCK,
        Pause = SDL_SCANCODE_PAUSE,
        NumLock = SDL_SCANCODE_NUMLOCKCLEAR,
        Keypad0 = SDL_SCANCODE_KP_0,
        Keypad1 = SDL_SCANCODE_KP_1,
        Keypad2 = SDL_SCANCODE_KP_2,
        Keypad3 = SDL_SCANCODE_KP_3,
        Keypad4 = SDL_SCANCODE_KP_4,
        Keypad5 = SDL_SCANCODE_KP_5,
        Keypad6 = SDL_SCANCODE_KP_6,
        Keypad7 = SDL_SCANCODE_KP_7,
        Keypad8 = SDL_SCANCODE_KP_8,
        Keypad9 = SDL_SCANCODE_KP_9,
        KeypadEnter = SDL_SCANCODE_KP_ENTER,
        KeypadPlus = SDL_SCANCODE_KP_PLUS,
        KeypadMinus = SDL_SCANCODE_KP_MINUS,
        KeypadMultiply = SDL_SCANCODE_KP_MULTIPLY,
        KeypadDivide = SDL_SCANCODE_KP_DIVIDE,
        KeypadPeriod = SDL_SCANCODE_KP_PERIOD,
    };

    struct Modifiers
    {
        SDL_Keymod bits = SDL_KMOD_NONE;
        bool ctrl() const { return (bits & SDL_KMOD_CTRL) != 0; }
        bool shift() const { return (bits & SDL_KMOD_SHIFT) != 0; }
        bool alt() const { return (bits & SDL_KMOD_ALT) != 0; }
        bool super() const { return (bits & SDL_KMOD_GUI) != 0; }
    };

    class Keyboard
    {
    public:
        const ButtonState& state(SDL_Scancode code) const
        {
            return keys_.at(static_cast<std::size_t>(code));
        }
        const ButtonState& state(Key key) const { return state(static_cast<SDL_Scancode>(key)); }
        bool down(Key key) const { return state(key).down; }
        bool pressed(Key key) const { return state(key).pressed; }
        bool released(Key key) const { return state(key).released; }
        bool repeated(Key key) const { return state(key).repeated; }
        Modifiers modifiers() const { return modifiers_; }
        bool ctrl() const { return modifiers_.ctrl(); }
        bool shift() const { return modifiers_.shift(); }
        bool alt() const { return modifiers_.alt(); }
        bool super() const { return modifiers_.super(); }

    private:
        friend struct Input;
        std::array<ButtonState, SDL_SCANCODE_COUNT> keys_{};
        Modifiers modifiers_;
    };
}
