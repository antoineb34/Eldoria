#include "Options.h"

#include <charconv>
#include <stdexcept>
#include <string>
#include <system_error>

namespace eld::app::editor
{
    std::string_view usage()
    {
        return "Usage: eldoria-editor [--width PIXELS] [--height PIXELS] [--backend opengl] [--help]\n";
    }

    Options parseOptions(int argc, char** argv)
    {
        Options options;

        for (int i = 1; i < argc; ++i)
        {
            const std::string_view argument = argv[i];

            if (argument == "--help" || argument == "-h")
            {
                options.help = true;
                continue;
            }

            if (argument == "--backend")
            {
                if (++i == argc)
                    throw std::invalid_argument("--backend requires a value");
                options.graphicsApi = platform::parseGraphicsApi(argv[i]);
                continue;
            }

            if (argument != "--width" && argument != "--height")
                throw std::invalid_argument("Unknown option: " + std::string(argument));

            if (++i == argc)
                throw std::invalid_argument(std::string(argument) + " requires a value");

            const std::string_view value = argv[i];
            const auto end = value.data() + value.size();
            int pixels = 0;
            const auto result = std::from_chars(value.data(), end, pixels);

            if (result.ec != std::errc{} || result.ptr != end || pixels <= 0)
                throw std::invalid_argument(std::string(argument) + " requires a positive integer");

            if (argument == "--width")
                options.width = pixels;
            else
                options.height = pixels;
        }

        return options;
    }
}
