#pragma once

#include <nlohmann/json_fwd.hpp>

#include "definition/DefinitionSession.h"

namespace eld::forge {

nlohmann::json definitionFields(const DefinitionDraft& draft);
void applyDefinitionFields(DefinitionDraft& draft, const nlohmann::json& fields);
nlohmann::json readDefinitionFields(std::string_view fields);

}
