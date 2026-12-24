#include "Options.h"

#include <stdexcept>
#include <string>
#include <string_view>

namespace eld::app::editor
{
    Options parseOptions(int argc, char** argv)
    {
        Options options;
        bool cacheSpecified = false;
        for (int i = 1; i < argc; ++i)
        {
            const std::string_view argument = argv[i];
            if (argument == "--help" || argument == "-h")
            {
                options.help = true;
                continue;
            }
            if (argument != "--cache")
                throw std::invalid_argument("Unknown option: " + std::string(argument));
            if (cacheSpecified)
                throw std::invalid_argument("--cache was specified twice");
            if (++i >= argc || argv[i][0] == '\0' || std::string_view(argv[i]).starts_with("-"))
                throw std::invalid_argument("--cache requires a directory");

            options.cache = argv[i];
            cacheSpecified = true;
        }
        return options;
    }
}
