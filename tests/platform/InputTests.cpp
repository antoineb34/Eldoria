#include "platform/Input.h"
#include <SDL3/SDL.h>
#include <iostream>
#include <stdexcept>

using namespace eld::platform;

#define CHECK(expr) do { if (!(expr)) throw std::runtime_error(#expr); } while (false)

int main()
try
{
    Input input;
    const auto& keys = input.keyboard();
    const auto& mouse = input.mouse();
    const auto send = [&](const SDL_Event& event) { input.handleEvent(event, 7); };

    SDL_Event e{};
    e.key.type = SDL_EVENT_KEY_DOWN;
    e.key.windowID = 8;
    e.key.scancode = SDL_SCANCODE_W;
    e.key.key = SDLK_Z;
    e.key.mod = SDL_KMOD_LCTRL | SDL_KMOD_RSHIFT | SDL_KMOD_LALT | SDL_KMOD_RGUI;
    send(e);
    CHECK(input.events().empty());
    e.key.windowID = 7;
    e.key.timestamp = 123;
    send(e);
    CHECK(keys.down(Key::W) && keys.pressed(Key::W));
    CHECK(keys.ctrl() && keys.shift() && keys.alt() && keys.super());
    CHECK(input.events()[0].timestamp == 123);
    CHECK(std::get<KeyEvent>(input.events()[0].data).logical == SDLK_Z);
    input.beginFrame();
    CHECK(keys.down(Key::W) && !keys.pressed(Key::W));
    e.key.repeat = true;
    send(e);
    CHECK(keys.repeated(Key::W) && !keys.pressed(Key::W));
    e.key.type = SDL_EVENT_KEY_UP;
    e.key.mod = SDL_KMOD_NONE;
    e.key.repeat = false;
    send(e);
    CHECK(keys.released(Key::W) && !keys.down(Key::W));
    CHECK(!keys.ctrl() && input.events()[0].modifiers.ctrl());

    input.beginFrame();
    e = {};
    e.edit.type = SDL_EVENT_TEXT_EDITING;
    e.edit.windowID = 7;
    e.edit.text = "é";
    e.edit.start = 1;
    e.edit.length = 0;
    send(e);
    input.beginFrame();
    CHECK(input.text().composition().text == "é" && input.text().composition().start == 1);
    e = {};
    e.text.type = SDL_EVENT_TEXT_INPUT;
    e.text.windowID = 7;
    char text[] = "Québec";
    e.text.text = text;
    send(e);
    text[0] = 'X';
    CHECK(input.text().characters() == "Québec" && input.text().composition().text.empty());
    CHECK(std::get<TextCommit>(input.events()[0].data).text == "Québec");

    input.beginFrame();
    CHECK(input.text().characters().empty());
    const auto click = [&](bool down, Uint8 count, float x, Uint8 button = SDL_BUTTON_LEFT)
    {
        SDL_Event event{};
        event.button.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        event.button.button = button;
        event.button.clicks = count;
        event.button.x = x;
        event.button.windowID = 7;
        send(event);
    };
    for (Uint8 i = 1; i <= 3; ++i)
    {
        click(true, i, 10.0f * i);
        click(false, i, 10.0f * i + 1);
    }
    constexpr auto left = MouseButton::Left;
    CHECK(mouse.doubleClicked(left) && mouse.tripleClicked(left));
    CHECK(mouse.pressed(left) && mouse.released(left) && !mouse.down(left));
    CHECK(mouse.button(left).pressPosition.x == 30 && mouse.button(left).releasePosition.x == 31);
    CHECK(input.events().size() == 6);
    CHECK(std::get<PointerEvent>(input.events()[0].data).position.x == 10);
    CHECK(std::get<PointerEvent>(input.events()[2].data).clicks == 2);

    input.beginFrame();
    CHECK(!mouse.doubleClicked(left) && !mouse.tripleClicked(left));
    e = {};
    e.motion.type = SDL_EVENT_MOUSE_MOTION;
    e.motion.windowID = 7;
    e.motion.x = 10;
    e.motion.xrel = 10;
    send(e);
    click(true, 1, 10, SDL_BUTTON_MIDDLE);
    e.motion.x = 16;
    e.motion.xrel = 6;
    send(e);
    CHECK(mouse.dragging(MouseButton::Middle) && !mouse.dragging(MouseButton::Middle, 7));
    click(false, 1, 16, SDL_BUTTON_MIDDLE);
    send(e);
    CHECK(mouse.delta().x == 22 && mouse.button(MouseButton::Middle).dragDelta.x == 6);
    input.beginFrame();
    CHECK(mouse.button(MouseButton::Middle).dragDelta.x == 0);

    e = {};
    e.wheel.type = SDL_EVENT_MOUSE_WHEEL;
    e.wheel.windowID = 7;
    e.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
    e.wheel.x = 0.25f;
    e.wheel.y = -1;
    send(e);
    send(e);
    CHECK(mouse.scroll().x == -0.5f && mouse.scroll().y == 2);
    CHECK(input.events().size() == 2);

    input.beginFrame();
    e = {};
    e.drop.windowID = 7;
    e.drop.type = SDL_EVENT_DROP_FILE;
    char path[] = "tree.obj";
    e.drop.data = path;
    send(e);
    path[0] = 'X';
    e.drop.type = SDL_EVENT_DROP_TEXT;
    e.drop.data = "test";
    send(e);
    CHECK(std::get<Drop>(input.events()[0].data).data == "tree.obj");
    CHECK(std::get<Drop>(input.events()[1].data).kind == Drop::Kind::Text);

    e = {};
    e.window.windowID = 7;
    e.window.type = SDL_EVENT_WINDOW_MOUSE_ENTER;
    send(e);
    CHECK(mouse.inside());
    e.window.type = SDL_EVENT_WINDOW_MOUSE_LEAVE;
    send(e);
    CHECK(!mouse.inside());
    for (Uint8 i = 1; i <= 5; ++i)
        click(true, 1, 0, i);
    e.window.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    send(e);
    input.releaseAll();
    for (auto b : {left, MouseButton::Middle, MouseButton::Right, MouseButton::Back, MouseButton::Forward})
        CHECK(!mouse.down(b) && !mouse.released(b) && mouse.button(b).cancelled);
    CHECK(std::get<WindowEvent>(input.events().back().data) == WindowEvent::FocusLost);
    input.beginFrame();
    CHECK(input.events().empty() && !mouse.button(left).cancelled);
    std::cout << "Desktop input checks passed.\n";
}
catch (const std::exception& error)
{
    std::cerr << "Input check failed: " << error.what() << '\n';
    return 1;
}
