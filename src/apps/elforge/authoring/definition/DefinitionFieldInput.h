#pragma once

#include <string>
#include <string_view>
#include <nlohmann/json.hpp>

#include "definition/DefinitionFields.h"
#include "session/Validation.h"

namespace eld::elforge {

// The native type of an unset parameter is still a character. Strings with
// embedded zero bytes need JSON escaping to survive ImGui's C-string buffer.
class DefinitionFieldInput {
public:
    DefinitionFieldInput(forge::DefinitionFamily family, std::string_view field, const nlohmann::json& value)
        : family_(family), field_(field), character_(family == forge::DefinitionFamily::Parameter && field == "type"),
          plainText_((character_ || value.is_string()) && (!value.is_string() ||
                     value.get_ref<const std::string&>().find('\0') == std::string::npos)) {}

    std::string display(const nlohmann::json& value) const {
        if (character_ && value.is_null()) return {};
        return plainText_ ? value.get<std::string>() : value.dump();
    }

    nlohmann::json read(std::string_view input) const {
        using Json = nlohmann::json;
        if (plainText_) {
            const auto value = character_ && input.empty() ? Json(nullptr) : Json(input);
            (void)forge::parseDefinitionFields(family_, {{field_,value}});
            return value;
        }
        // Use the recipe parser's duplicate-key and depth checks even for
        // nested entries. A property input can only modify its own field.
        const auto text = "{" + Json(field_).dump() + ":" + std::string(input) + "}";
        const auto fields = forge::definitionFields(forge::parseDefinitionFieldText(family_,text));
        if (fields.size() != 1)
            throw forge::ForgeError(forge::ErrorKind::Operation, "Edit one definition field at a time");
        return fields.at(field_);
    }

private:
    forge::DefinitionFamily family_;
    std::string field_;
    bool character_;
    bool plainText_;
};

} // namespace eld::elforge
