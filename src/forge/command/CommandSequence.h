#pragma once

#include <vector>
#include "command/Command.h"
#include "image/ImageTarget.h"
#include "model/ModelTarget.h"
#include "world/WorldTarget.h"

namespace eld::forge {

using CommandTarget = std::variant<ImageTarget, ModelTarget, WorldTarget>;

struct CommandSequence {
    CommandTarget target;
    std::vector<Command> commands;

    void append(const CommandSequence& next);
};

}
