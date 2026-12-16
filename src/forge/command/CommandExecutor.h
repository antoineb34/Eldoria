#pragma once

#include "command/CommandSequence.h"

namespace eld::forge {

class ImageSession;
class ModelSession;
namespace animation { class FrameSession; }

class CommandExecutor {
public:
    void execute(ImageSession& session, const CommandSequence& sequence) const;
    void execute(ModelSession& session, const CommandSequence& sequence) const;
    void execute(animation::FrameSession& session, const CommandSequence& sequence) const;
};

}
