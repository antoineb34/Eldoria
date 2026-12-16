#pragma once

#include <variant>
#include "image/ImageCommand.h"

namespace eld::forge {

using Command = std::variant<ImageCommand>;

}
