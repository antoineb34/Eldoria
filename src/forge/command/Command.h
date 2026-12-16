#pragma once

#include <variant>
#include "animation/FrameCommand.h"
#include "image/ImageCommand.h"
#include "model/ModelCommand.h"

namespace eld::forge {

using Command = std::variant<ImageCommand, ModelCommand, animation::FrameCommand>;

}
