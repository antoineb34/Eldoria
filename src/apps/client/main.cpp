#include "Application.h"
#include "Options.h"

#include "runtime/Runtime.h"
#include "runtime/session/NetworkSession.h"
#include "assets/Assets.h"
#include "host/Window.h"

#include <cstdlib>
#include <exception>
#include <iostream>

int main(int argc, char** argv)
{
    try
    {
        const auto options =
            eld::app::client::parseOptions(argc, argv);

        eld::host::Window window(options.title);

        eld::asset::Assets assets(options.cache);

        eld::runtime::NetworkSession session;
        session.connect(options.host, options.port);

        eld::runtime::Runtime runtime(assets, session);

        return eld::app::client::run(window, runtime);
    }
    catch (const std::exception& error)
    {
        std::cerr << "Eldoria: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
