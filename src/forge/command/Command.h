#pragma once

#include <variant>
#include "definition/DefinitionCommand.h"
#include "animation/FrameCommand.h"
#include "image/ImageCommand.h"
#include "model/ModelCommand.h"

namespace eld::forge {

using Command = std::variant<ImageCommand, ModelCommand, DefinitionCommand, animation::FrameCommand>;

}
