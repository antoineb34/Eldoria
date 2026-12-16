#pragma once

#include <variant>
#include "definition/DefinitionCommand.h"
#include "image/ImageCommand.h"
#include "model/ModelCommand.h"

namespace eld::forge {

using Command = std::variant<ImageCommand, ModelCommand, DefinitionCommand>;

}
