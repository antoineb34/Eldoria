#pragma once

#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace eld::forge::diagnostics {

// Domain identifiers and known schema values are the only user-provided text
// copied to diagnostics. Free text and raw exception messages stay private.
std::string label(std::string_view value);
std::string errorCategory(std::string_view value);
std::string errorMessage(std::string_view category, std::string_view raw);
nlohmann::json requestFields(const nlohmann::json& request);
nlohmann::json resultFields(const nlohmann::json& reply);
nlohmann::json domainFields(const nlohmann::json& value);
nlohmann::json annotationFields(const nlohmann::json& fields);
nlohmann::json sanitizedRecipe(const nlohmann::json& recipe);

}
