#pragma once

#include <filesystem>
#include <span>
#include <string_view>

#include "command/CommandSequence.h"

int runFrameCommands(const std::filesystem::path& cachePath, std::string_view action,
    eld::forge::CommandSequence sequence, std::span<char*> arguments);
