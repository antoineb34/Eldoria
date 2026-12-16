#pragma once

#include "command/CommandSequence.h"

namespace eld::forge {

class ImageSession;

class CommandExecutor {
public:
    void execute(ImageSession& session, const CommandSequence& sequence) const;
};

}
