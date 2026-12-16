#pragma once

#include "image/ImageOperation.h"

namespace eld::forge {

struct ImageCommand {
    std::variant<Selection, ImageOperation> action;
};

}
