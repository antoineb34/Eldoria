#include "../../../../diagnostics/Profile.h"

#include "command/CommandExecutor.h"

#include "animation/FrameSession.h"
#include "image/ImageSession.h"
#include "definition/DefinitionSession.h"
#include "model/ModelSession.h"
#include "world/WorldSession.h"
#include "session/Validation.h"

namespace eld::forge {

void CommandSequence::append(const CommandSequence& next) {
    if (target != next.target) throw ForgeError(ErrorKind::Target, "Cannot append recipes with different targets");
    // Copy before insertion so appending a sequence to itself is defined.
    const auto commandsToAppend = next.commands;
    commands.insert(commands.end(), commandsToAppend.begin(), commandsToAppend.end());
}

void CommandExecutor::execute(ImageSession& session, const CommandSequence& sequence) const {
    const eld::diagnostics::Scope timing(eld::diagnostics::Stage::CommandExecution);
    session.execute(sequence);
}

void CommandExecutor::execute(ModelSession& session, const CommandSequence& sequence) const {
    const eld::diagnostics::Scope timing(eld::diagnostics::Stage::CommandExecution);
    session.execute(sequence);
}

void CommandExecutor::execute(DefinitionSession& session, const CommandSequence& sequence) const {
    const eld::diagnostics::Scope timing(eld::diagnostics::Stage::CommandExecution);
    session.execute(sequence);
}

void CommandExecutor::execute(animation::FrameSession& session, const CommandSequence& sequence) const {
    const eld::diagnostics::Scope timing(eld::diagnostics::Stage::CommandExecution);
    session.execute(sequence);
}

void CommandExecutor::execute(WorldSession& session, const CommandSequence& sequence,
                              const floor::FloorStore* floors) const {
    const eld::diagnostics::Scope timing(eld::diagnostics::Stage::CommandExecution);
    session.execute(sequence, floors);
}

}
