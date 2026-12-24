#pragma once

#include <optional>
#include <span>
#include <string_view>

std::optional<int> runProceduralCommands(std::string_view action, std::span<char*> args);
