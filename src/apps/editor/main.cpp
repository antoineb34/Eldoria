#include "Application.h"
#include "Options.h"

#include <cstdlib>
#include <exception>
#include <iostream>

namespace editor = eld::app::editor;

int main(int argc, char** argv)
{
    try
    {
        const auto options = editor::parseOptions(argc, argv);

        if (options.help)
        {
            std::cout << editor::usage();
            return EXIT_SUCCESS;
        }

        editor::Application application(options);
        return application.run();
    }
    catch (const std::exception& error)
    {
        std::cerr << "Eldoria Editor: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
