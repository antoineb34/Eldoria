#pragma once

#include <filesystem>
#include <string>
#include "command/CommandSequence.h"

namespace eld::forge {

class CommandWriter {
public:
    std::string write(const CommandSequence& sequence) const;
    // Live edits already have a target. Avoid re-encoding its staged source.
    std::string writeCommands(const CommandSequence& sequence) const;
    void save(const std::filesystem::path& file, const CommandSequence& sequence) const;
};

}
