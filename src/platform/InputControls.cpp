#include "InputControls.h"
#include "Window.h"

#include <stdexcept>

namespace eld::platform
{
    bool setTextInput(const Window& window, bool enabled)
    {
        return enabled ? SDL_StartTextInput(window.native()) : SDL_StopTextInput(window.native());
    }

    bool setTextInputArea(const Window& window, SDL_Rect area, int cursorOffset)
    {
        return SDL_SetTextInputArea(window.native(), &area, cursorOffset);
    }

    bool setRelativeMouseMode(const Window& window, bool enabled)
    {
        return SDL_SetWindowRelativeMouseMode(window.native(), enabled);
    }

    bool captureMouse(bool enabled)
    {
        return SDL_CaptureMouse(enabled);
    }

    bool showCursor(bool visible)
    {
        return visible ? SDL_ShowCursor() : SDL_HideCursor();
    }

    Cursor createCursor(SDL_SystemCursor shape)
    {
        Cursor cursor(SDL_CreateSystemCursor(shape), SDL_DestroyCursor);
        if (!cursor)
            throw std::runtime_error(SDL_GetError());
        return cursor;
    }

    bool setCursor(const Cursor& cursor)
    {
        return cursor && SDL_SetCursor(cursor.get());
    }

    bool resetCursor()
    {
        auto* cursor = SDL_GetDefaultCursor();
        return cursor && SDL_SetCursor(cursor);
    }

    std::string clipboardText()
    {
        std::unique_ptr<char, decltype(&SDL_free)> text(SDL_GetClipboardText(), SDL_free);
        if (!text)
            throw std::runtime_error(SDL_GetError());
        return text.get();
    }

    bool setClipboardText(const std::string& text)
    {
        return SDL_SetClipboardText(text.c_str());
    }
}
