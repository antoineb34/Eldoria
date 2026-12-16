#include "command/CommandExecutor.h"

#include "image/ImageSession.h"
#include "model/ModelSession.h"
#include "session/Validation.h"

namespace eld::forge {

void CommandSequence::append(const CommandSequence& next) {
    if (target != next.target) throw ForgeError(ErrorKind::Target, "Cannot append recipes with different targets");
    // Copy before insertion so appending a sequence to itself is defined.
    const auto commandsToAppend = next.commands;
    commands.insert(commands.end(), commandsToAppend.begin(), commandsToAppend.end());
}

void CommandExecutor::execute(ImageSession& session, const CommandSequence& sequence) const {
    session.execute(sequence);
}

std::vector<ModelCommandResult> CommandExecutor::execute(ModelSession& session, const CommandSequence& sequence) const {
    const auto* target = std::get_if<ModelTarget>(&sequence.target);
    if (!target || *target != session.target()) {
        throw ForgeError(ErrorKind::Target, "Recipe target does not match the model session");
    }
    std::vector<ModelCommandResult> results;
    results.reserve(sequence.commands.size());
    for (std::size_t i = 0; i < sequence.commands.size(); ++i) {
        try {
            const auto* command = std::get_if<ModelCommand>(&sequence.commands[i]);
            if (!command) {
                throw ForgeError(ErrorKind::Recipe, "Image command in a model recipe");
            }
            results.push_back(session.execute(*command));
        } catch (const ForgeError& error) {
            throw ForgeError(error.kind(), "Command " + std::to_string(i + 1) + ": " + error.what());
        }
    }
    return results;
}

}
