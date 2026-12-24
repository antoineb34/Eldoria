#pragma once

#include <filesystem>
#include <span>
#include <string_view>

#include "command/CommandSequence.h"

int runDefinitionCommands(const std::filesystem::path& cache, std::string_view action,
                          eld::forge::CommandSequence sequence, std::span<char*> args);
