#include "Application.h"
#include "Options.h"

#include "runtime/Runtime.h"
#include "runtime/session/NetworkSession.h"
#include "assets/Assets.h"
#include "platform/Window.h"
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

        eld::platform::Window window(options.title, 1280, 720);
        eld::render::Renderer renderer(window);
        window.show();

        eld::asset::Assets assets(options.cache);

        eld::runtime::NetworkSession session;
        session.connect(options.host, options.port);

        eld::runtime::Runtime runtime(assets, session, renderer);

        return eld::app::client::run(window, renderer, runtime);
    }
    catch (const std::exception& error)
    {
        std::cerr << "Eldoria: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
