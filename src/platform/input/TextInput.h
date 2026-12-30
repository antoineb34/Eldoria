#pragma once

#include <string>

namespace eld::platform
{
    struct Composition
    {
        std::string text;
        int start = -1;
        int length = -1;
    };

    class TextInput
    {
    public:
        const std::string& characters() const { return characters_; }
        const Composition& composition() const { return composition_; }

    private:
        friend struct Input;
        std::string characters_;
        Composition composition_;
    };
}
