#pragma once

namespace eld::platform
{
    struct ButtonState
    {
        bool down = false;
        bool pressed = false;
        bool released = false;
        bool repeated = false;

        void beginFrame() { pressed = released = repeated = false; }

        void setDown(bool value)
        {
            if (down == value)
                return;
            down = value;
            if (value)
                pressed = true;
            else
                released = true;
        }
    };
}
