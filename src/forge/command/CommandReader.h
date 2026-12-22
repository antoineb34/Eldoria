#pragma once

#include <filesystem>
#include <string_view>
#include <nlohmann/json_fwd.hpp>
#include "command/CommandSequence.h"

namespace eld::forge {

class CommandReader {
public:
    CommandSequence read(std::string_view json) const;
    // Decode a batch for a live target whose immutable input is already validated.
    CommandSequence readCommands(CommandTarget target, const nlohmann::json& commands) const;
    static void resolveImports(CommandSequence& sequence, const std::filesystem::path& directory);
    CommandSequence load(const std::filesystem::path& file) const;
    DefinitionCommand readDefinitionEdit(DefinitionFamily family, std::string_view fields) const;
};

}
