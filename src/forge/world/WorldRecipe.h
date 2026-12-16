#pragma once

#include <nlohmann/json_fwd.hpp>

#include "WorldCommand.h"
#include "WorldTarget.h"

namespace eld::forge::world_recipe {

WorldTarget readTarget(const nlohmann::json& value);
WorldCommand readCommand(const nlohmann::json& value);
nlohmann::json writeTarget(const WorldTarget& target);
nlohmann::json writeCommand(const WorldCommand& command);

}
