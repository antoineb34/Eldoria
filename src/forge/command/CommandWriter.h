#pragma once

#include <filesystem>
#include <string>
#include "command/CommandSequence.h"

namespace eld::forge {

class CommandWriter {
public:
    std::string write(const CommandSequence& sequence) const;
    void save(const std::filesystem::path& file, const CommandSequence& sequence) const;
};

}
