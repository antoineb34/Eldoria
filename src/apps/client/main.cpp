#include "Application.h"
#include "Options.h"

#include "runtime/Runtime.h"
#include "runtime/session/NetworkSession.h"
#include "assets/Assets.h"
#include "host/Host.h"

#include <cstdlib>
#include <exception>
#include <iostream>

int main(int argc, char** argv)
{
    try
    {
        const auto options =
            eld::app::client::parseOptions(argc, argv);

        eld::Host host({.title = options.title, .width = 1280, .height = 720});
        host.show();

        eld::asset::Assets assets(options.cache);

        eld::runtime::NetworkSession session;
        session.connect(options.host, options.port);

        eld::runtime::Runtime runtime(assets, session, host.renderer());

        return eld::app::client::run(host, runtime);
    }
    catch (const std::exception& error)
    {
        std::cerr << "Eldoria: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
