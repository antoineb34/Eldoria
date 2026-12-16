#pragma once

#include "command/CommandSequence.h"

namespace eld::floor { class FloorStore; }

namespace eld::forge {

class ImageSession;
class ModelSession;
class WorldSession;

class CommandExecutor {
public:
    void execute(ImageSession& session, const CommandSequence& sequence) const;
    void execute(ModelSession& session, const CommandSequence& sequence) const;
    void execute(WorldSession& session, const CommandSequence& sequence, const floor::FloorStore* floors = nullptr) const;
};

}
