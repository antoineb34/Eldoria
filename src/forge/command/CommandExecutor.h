#pragma once

#include "command/CommandSequence.h"

namespace eld::forge {

class ImageSession;
class ModelSession;

class CommandExecutor {
public:
    void execute(ImageSession& session, const CommandSequence& sequence) const;
    std::vector<ModelCommandResult> execute(ModelSession& session, const CommandSequence& sequence) const;
};

}
