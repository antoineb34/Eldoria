#pragma once

#include <stdexcept>
#include <string>
#include <string_view>

namespace eld::platform
{
    // The desktop graphics API must be chosen before SDL creates the window.
    enum class GraphicsApi { OpenGL };

    inline GraphicsApi parseGraphicsApi(std::string_view value)
    {
        if (value == "opengl")
            return GraphicsApi::OpenGL;

        throw std::invalid_argument("Unsupported graphics backend '" +
                                    std::string(value) + "'. Available: opengl");
    }
}
