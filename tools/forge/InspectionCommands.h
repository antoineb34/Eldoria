#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string_view>

std::optional<int> runInspectionCommands(const std::filesystem::path& cache, std::string_view action,
                                         std::span<char*> args);
