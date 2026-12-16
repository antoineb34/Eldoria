#pragma once

#include <variant>
#include "definition/DefinitionCommand.h"
#include "animation/FrameCommand.h"
#include "image/ImageCommand.h"
#include "model/ModelCommand.h"
#include "world/WorldCommand.h"

namespace eld::forge {

using Command = std::variant<ImageCommand, ModelCommand, DefinitionCommand, animation::FrameCommand, WorldCommand>;

}
