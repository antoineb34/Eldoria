#pragma once

#include <filesystem>
#include <span>

int runAliasCommands(const std::filesystem::path& cache, std::span<char*> args);
