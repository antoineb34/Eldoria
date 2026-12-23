#include "app/ClientOptions.h"
#include "Client.h"
#include "network/NetworkSession.h"
#include "assets/Assets.h"
#include "host/Window.h"

#include <cstdlib>
#include <exception>
#include <iostream>

int main(int argc, char** argv)
{
    try
    {
        const auto options = eld::client::parseClientOptions(argc, argv);

        eld::host::Window window(options.title);

        eld::asset::Assets assets(options.cache);

        eld::client::NetworkSession session;
        session.connect(options.host, options.port);

        eld::client::Client client(window, assets, session);

        return client.run();
    }
    catch (const std::exception& error)
    {
        std::cerr << "ElClient: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
