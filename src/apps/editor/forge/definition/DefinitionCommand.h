#pragma once

#include <bitset>
#include <cstdint>
#include <optional>
#include <string_view>
#include <variant>

#include "definition/floor/FloorDefinition.h"
#include "definition/identity_kit/IdentityKitDefinition.h"
#include "definition/item/ItemDefinition.h"
#include "definition/location/LocationDefinition.h"
#include "definition/message/MessageDefinition.h"
#include "definition/message_animation/MessageAnimationDefinition.h"
#include "definition/npc/NpcDefinition.h"
#include "definition/parameter/ParameterDefinition.h"
#include "definition/sequence/SequenceDefinition.h"
#include "definition/spot_animation/SpotAnimationDefinition.h"
#include "definition/varbit/VarbitDefinition.h"
#include "definition/varp/VarpDefinition.h"

namespace eld::forge {

enum class DefinitionFamily : std::uint8_t {
    Floor, IdentityKit, Item, Location, Message, MessageAnimation,
    Npc, Parameter, Sequence, SpotAnimation, Varbit, Varp
};

std::string_view definitionFamilyName(DefinitionFamily family);
DefinitionFamily definitionFamily(std::string_view name);

struct DefinitionTarget {
    DefinitionFamily family;
    std::optional<std::uint16_t> id; // A missing ID requests a new definition.
    std::optional<std::uint16_t> copyFrom;
    bool operator==(const DefinitionTarget&) const = default;
};

using DefinitionDraft = std::variant<floor::FloorDefinition, identity_kit::IdentityKitDefinition,
    item::ItemDefinition, location::LocationDefinition, message::MessageDefinition,
    message_animation::MessageAnimationDefinition, npc::NpcDefinition, parameter::ParameterDefinition,
    sequence::SequenceDefinition, spot_animation::SpotAnimationDefinition, varbit::VarbitDefinition,
    varp::VarpDefinition>;

struct DefinitionCommand {
    DefinitionDraft values;
    // A missing field selection replaces the entire typed definition.
    std::optional<std::bitset<64>> fields;
    bool operator==(const DefinitionCommand&) const = default;
};

}
