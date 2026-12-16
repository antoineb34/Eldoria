#include "DefinitionCommands.h"

#include <iostream>
#include <nlohmann/json.hpp>

#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "definition/DefinitionSession.h"

using namespace eld::forge;

namespace {

nlohmann::json errors(const Validation& validation) {
    auto result = nlohmann::json::array();
    for (const auto& error : validation.errors) result.push_back(error.message);
    return result;
}

}

int runDefinitionCommands(const std::filesystem::path& cache, std::string_view action,
                          CommandSequence sequence, std::span<char*> args) {
    while (args.size() >= 2 && std::string_view(args[0]) == "--append") {
        sequence.append(CommandReader{}.load(args[1]));
        args = args.subspan(2);
    }
    if (action == "canonicalize" && args.size() == 1) {
        CommandWriter{}.save(args.front(), sequence);
        return 0;
    }
    const bool exportRecipe = action == "export" && args.size() == 1;
    if (!args.empty() && !exportRecipe)
        throw ForgeError(ErrorKind::Recipe, "Unexpected arguments for definition " + std::string(action));

    DefinitionSession session(eld::cache::Cache(cache), std::get<DefinitionTarget>(sequence.target));
    CommandExecutor{}.execute(session, sequence);

    if (exportRecipe) {
        CommandWriter{}.save(args.front(), session.recipe());
    } else if (action == "inspect" || action == "execute") {
        std::cout << session.inspect() << '\n';
    } else if (action == "preview") {
        const auto result = session.preview();
        const auto size = result.nativeBytes ? nlohmann::json(*result.nativeBytes) : nlohmann::json(nullptr);
        std::cout << nlohmann::json{{"draft", nlohmann::json::parse(session.inspect())},
                                   {"changes", nlohmann::json::parse(session.compare())},
                                   {"native_bytes", size}, {"native_errors", errors(result.native)},
                                   {"reference_errors", errors(result.references)}}.dump(2) << '\n';
    } else if (action == "compare") {
        std::cout << session.compare() << '\n';
    } else if (action == "validate") {
        const auto result = session.validate();
        std::cout << nlohmann::json{{"valid", result.valid()}, {"errors", errors(result)}}.dump(2) << '\n';
        return result.valid() ? 0 : 2;
    } else if (action == "commit") {
        const auto saved = session.commit();
        std::cout << nlohmann::json{{"family", definitionFamilyName(saved.family)}, {"id", *saved.id}}.dump(2) << '\n';
    } else {
        throw ForgeError(ErrorKind::Recipe, "Unknown definition action " + std::string(action));
    }
    return 0;
}
