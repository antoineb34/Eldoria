#pragma once

#include <filesystem>
#include <span>
#include <string_view>

#include "command/CommandSequence.h"

int runModelCommands(const std::filesystem::path& cache, std::string_view action,
                     const eld::forge::CommandSequence& sequence, std::span<char*> arguments);
