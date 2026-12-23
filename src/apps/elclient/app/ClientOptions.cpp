#include "ClientOptions.h"

#include <charconv>
#include <stdexcept>
#include <string_view>

namespace eld::client
{
    ClientOptions parseClientOptions(int argc, char** argv)
    {
        ClientOptions options;

        for (int i = 1; i < argc; ++i)
        {
            const std::string_view argument = argv[i];

            const auto value = [&]() -> std::string_view
            {
                if (++i >= argc)
                {
                    throw std::invalid_argument(
                        "Missing value for " + std::string(argument));
                }

                return argv[i];
            };

            if (argument == "--host")
            {
                options.host = value();
            }
            else if (argument == "--port")
            {
                const auto text = value();
                const auto end = text.data() + text.size();

                const auto [parsed, error] =
                    std::from_chars(text.data(), end, options.port);

                if (error != std::errc{} ||
                    parsed != end ||
                    options.port == 0)
                {
                    throw std::invalid_argument("Invalid port");
                }
            }
            else if (argument == "--title")
            {
                options.title = value();
            }
            else if (argument == "--cache")
            {
                options.cache = value();
            }
            else
            {
                throw std::invalid_argument(
                    "Unknown option: " + std::string(argument));
            }
        }

        return options;
    }
}
