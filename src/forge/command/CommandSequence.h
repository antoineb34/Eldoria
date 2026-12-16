#pragma once

#include <vector>
#include "command/Command.h"
#include "image/ImageTarget.h"
#include "model/ModelTarget.h"

namespace eld::forge {

using CommandTarget = std::variant<ImageTarget, ModelTarget, DefinitionTarget, animation::FrameTarget>;

struct CommandSequence {
    CommandTarget target;
    std::vector<Command> commands;

    void append(const CommandSequence& next);
};

}
