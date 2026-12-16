#pragma once

#include <nlohmann/json_fwd.hpp>

#include "definition/DefinitionCommand.h"

namespace eld::forge {

DefinitionDraft emptyDefinition(DefinitionFamily family);
void applyDefinitionCommand(DefinitionDraft& draft, const DefinitionCommand& command);

nlohmann::json definitionFields(const DefinitionDraft& draft);
nlohmann::json definitionFields(const DefinitionCommand& command);
DefinitionCommand parseDefinitionFields(DefinitionFamily family, const nlohmann::json& fields);
DefinitionCommand parseDefinitionFieldText(DefinitionFamily family, std::string_view fields);

}
