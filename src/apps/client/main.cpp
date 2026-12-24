#include "Application.h"
#include "Options.h"

#include "runtime/Runtime.h"
#include "runtime/session/NetworkSession.h"
#include "assets/Assets.h"
#include "render/Renderer.h"

#include <cstdlib>
#include <exception>
#include <iostream>

int main(int argc, char** argv)
{
    try
    {
        const auto options =
            eld::app::client::parseOptions(argc, argv);

        eld::render::Renderer renderer(options.title);

        eld::asset::Assets assets(options.cache);

        eld::runtime::NetworkSession session;
        session.connect(options.host, options.port);

        eld::runtime::Runtime runtime(assets, session, renderer);

        return eld::app::client::run(renderer, runtime);
    }
    catch (const std::exception& error)
    {
        std::cerr << "Eldoria: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
