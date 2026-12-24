#include "Application.h"
#include "Options.h"

#include "assets/Assets.h"
#include "render/Renderer.h"

#include <cstdlib>
#include <exception>
#include <iostream>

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

        eld::render::Renderer renderer("Eldoria Editor", 1280, 800);

        eld::asset::Assets assets(options.cache);
        return eld::app::editor::run(renderer, assets);
    }
    catch (const std::exception& error)
    {
        std::cerr << "Eldoria Editor: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
