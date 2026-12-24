#include "Application.h"
#include "Options.h"

#include "assets/Assets.h"
#include "host/sdl/SdlOpenGLContext.h"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <stdexcept>

int main(int argc, char** argv)
{
    try
    {
        const auto options = eld::app::editor::parseOptions(argc, argv);
        if (options.help)
        {
            std::cout << "Usage: eldoria-editor [--cache DIR] [--help]\n";
            return EXIT_SUCCESS;
        }

        eld::host::SdlOpenGLContext host("Eldoria Editor", 1280, 800);
        if (!host.valid())
            throw std::runtime_error("Could not create the editor window");

        eld::asset::Assets assets(options.cache);
        return eld::app::editor::run(host, assets);
    }
    catch (const std::exception& error)
    {
        std::cerr << "Eldoria Editor: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
