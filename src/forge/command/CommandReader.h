#pragma once

#include <filesystem>
#include <string_view>
#include "command/CommandSequence.h"

namespace eld::forge {

class CommandReader {
public:
    CommandSequence read(std::string_view json) const;
    static void resolveImports(CommandSequence& sequence, const std::filesystem::path& directory);
    CommandSequence load(const std::filesystem::path& file) const;
    DefinitionCommand readDefinitionEdit(DefinitionFamily family, std::string_view fields) const;
};

}
