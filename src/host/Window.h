#pragma once

#include <string>
#include "sdl/SdlOpenGLContext.h"
#include "input/InputState.h"

namespace eld::host
{
    class Window
    {
    public:
        struct Size
        {
            int width;
            int height;
        };

        Size drawableSize() const;

        explicit Window(const std::string& title);

        bool processEvents();

        const InputState& input() const
        {
            return input_;
        }
        void present();

    private:
        SdlOpenGLContext context_;
        InputState input_;
    };
}
