#pragma once

#include <SDL3/SDL_mouse.h>
#include <memory>
#include <string>

namespace eld::platform
{
    class Window;

    // Desktop services run on the main thread. A false result means SDL failed.
    bool setTextInput(const Window& window, bool enabled);
    bool setTextInputArea(const Window& window, SDL_Rect area, int cursorOffset);
    bool setRelativeMouseMode(const Window& window, bool enabled);
    bool captureMouse(bool enabled);
    bool showCursor(bool visible);

    // Keep the selected cursor alive until replaced. Destroy it before the window.
    using Cursor = std::unique_ptr<SDL_Cursor, decltype(&SDL_DestroyCursor)>;
    Cursor createCursor(SDL_SystemCursor shape);
    bool setCursor(const Cursor& cursor);
    bool resetCursor();

    std::string clipboardText();
    bool setClipboardText(const std::string& text);
}
