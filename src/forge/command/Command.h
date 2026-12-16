#pragma once

#include <variant>
#include "image/ImageCommand.h"
#include "model/ModelCommand.h"
#include "world/WorldCommand.h"

namespace eld::forge {

using Command = std::variant<ImageCommand, ModelCommand, WorldCommand>;

}
