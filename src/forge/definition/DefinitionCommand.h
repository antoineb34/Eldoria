#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace eld::forge {

enum class DefinitionFamily : std::uint8_t {
    Floor, IdentityKit, Item, Location, Message, MessageAnimation,
    Npc, Parameter, Sequence, SpotAnimation, Varbit, Varp, Widget
};

std::string_view definitionFamilyName(DefinitionFamily family);
DefinitionFamily definitionFamily(std::string_view name);

struct DefinitionTarget {
    DefinitionFamily family;
    std::optional<std::uint16_t> id; // A missing ID requests a new definition.
    bool operator==(const DefinitionTarget&) const = default;
};

struct DefinitionCommand {
    // A JSON object containing named native fields to replace in the draft.
    std::string fields;
    bool operator==(const DefinitionCommand&) const = default;
};

}
