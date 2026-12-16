#pragma once

#include "command/CommandSequence.h"

namespace eld::forge {

class ImageSession;
class ModelSession;
class DefinitionSession;

class CommandExecutor {
public:
    void execute(ImageSession& session, const CommandSequence& sequence) const;
    void execute(ModelSession& session, const CommandSequence& sequence) const;
    void execute(DefinitionSession& session, const CommandSequence& sequence) const;
};

}
