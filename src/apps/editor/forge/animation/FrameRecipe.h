#pragma once

#include <string>

#include <nlohmann/json_fwd.hpp>

#include "animation/FrameCommand.h"

namespace eld::forge::frame_recipe {

animation::FrameTarget readTarget(const nlohmann::json& value);
animation::FrameCommand readCommand(const nlohmann::json& value, const std::string& type);
nlohmann::json writeTarget(const animation::FrameTarget& target);
nlohmann::json writeCommand(const animation::FrameCommand& command);

}
