#include "definition/DefinitionFields.h"
#include "session/Validation.h"

#include <limits>
#include <type_traits>
#include <unordered_set>

#include <nlohmann/json.hpp>

namespace eld::forge {
namespace {

using Json = nlohmann::json;

[[noreturn]] void invalid(std::string message) {
    throw ForgeError(ErrorKind::Operation, message);
}

// Native records expose byte strings. Latin-1 code points give each byte
// a reversible representation in JSON's UTF-8 strings.
std::string utf8(std::string_view bytes) {
    std::string result;
    for (const unsigned char byte : bytes) {
        if (byte >= 128) {
            result.push_back(static_cast<char>(0xc0 | (byte >> 6)));
            result.push_back(static_cast<char>(0x80 | (byte & 63)));
        } else {
            result.push_back(static_cast<char>(byte));
        }
    }
    return result;
}

std::string nativeText(const Json& node) {
    if (!node.is_string()) invalid("Expected a string");
    const auto& encoded = node.get_ref<const std::string&>();
    if (encoded.size() > 131070) invalid("Definition string exceeds the native length limit");
    std::string result;
    for (std::size_t index = 0; index < encoded.size(); ++index) {
        const auto byte = static_cast<unsigned char>(encoded[index]);
        if (byte < 128) {
            result.push_back(static_cast<char>(byte));
        } else {
            if ((byte != 0xc2 && byte != 0xc3) || index + 1 >= encoded.size()) {
                invalid("Definition string contains a character outside the native byte range");
            }
            const auto tail = static_cast<unsigned char>(encoded[++index]);
            if ((tail & 0xc0) != 0x80) invalid("Invalid UTF-8 in definition string");
            result.push_back(static_cast<char>(((byte & 3) << 6) | (tail & 63)));
        }
    }
    return result;
}

template<class Visit>
void members(const floor::FloorDefinition*, Visit field) {
    field("rgb", &floor::FloorDefinition::rgb);
    field("textureId", &floor::FloorDefinition::textureId);
    field("secondaryRgb", &floor::FloorDefinition::secondaryRgb);
    field("overlay", &floor::FloorDefinition::overlay);
    field("occlude", &floor::FloorDefinition::occlude);
    field("name", &floor::FloorDefinition::name);
}

template<class Visit>
void members(const identity_kit::IdentityKitDefinition*, Visit field) {
    field("bodyPartId", &identity_kit::IdentityKitDefinition::bodyPartId);
    field("selectable", &identity_kit::IdentityKitDefinition::selectable);
    field("modelIds", &identity_kit::IdentityKitDefinition::modelIds);
    field("recolorSources", &identity_kit::IdentityKitDefinition::recolorSources);
    field("recolorDestinations", &identity_kit::IdentityKitDefinition::recolorDestinations);
    field("headModelIds", &identity_kit::IdentityKitDefinition::headModelIds);
}

template<class Visit>
void members(const item::ItemRecolor*, Visit field) {
    field("source", &item::ItemRecolor::source);
    field("destination", &item::ItemRecolor::destination);
}

template<class Visit>
void members(const item::ItemStackVariant*, Visit field) {
    field("itemId", &item::ItemStackVariant::itemId);
    field("amount", &item::ItemStackVariant::amount);
}

template<class Visit>
void members(const item::ItemDefinition*, Visit field) {
    field("name", &item::ItemDefinition::name);
    field("description", &item::ItemDefinition::description);
    field("inventoryModelId", &item::ItemDefinition::inventoryModelId);
    field("zoom", &item::ItemDefinition::zoom);
    field("rotationX", &item::ItemDefinition::rotationX);
    field("rotationY", &item::ItemDefinition::rotationY);
    field("rotationZ", &item::ItemDefinition::rotationZ);
    field("offsetX", &item::ItemDefinition::offsetX);
    field("offsetY", &item::ItemDefinition::offsetY);
    field("opcode10Value", &item::ItemDefinition::opcode10Value);
    field("stackable", &item::ItemDefinition::stackable);
    field("value", &item::ItemDefinition::value);
    field("membersOnly", &item::ItemDefinition::membersOnly);
    field("wearPosition", &item::ItemDefinition::wearPosition);
    field("wearPosition2", &item::ItemDefinition::wearPosition2);
    field("wearPosition3", &item::ItemDefinition::wearPosition3);
    field("groundActions", &item::ItemDefinition::groundActions);
    field("inventoryActions", &item::ItemDefinition::inventoryActions);
    field("recolors", &item::ItemDefinition::recolors);
    field("maleModelIds", &item::ItemDefinition::maleModelIds);
    field("femaleModelIds", &item::ItemDefinition::femaleModelIds);
    field("maleModelOffset", &item::ItemDefinition::maleModelOffset);
    field("femaleModelOffset", &item::ItemDefinition::femaleModelOffset);
    field("maleHeadModelIds", &item::ItemDefinition::maleHeadModelIds);
    field("femaleHeadModelIds", &item::ItemDefinition::femaleHeadModelIds);
    field("noteItemId", &item::ItemDefinition::noteItemId);
    field("noteTemplateId", &item::ItemDefinition::noteTemplateId);
    field("stackVariants", &item::ItemDefinition::stackVariants);
    field("scaleX", &item::ItemDefinition::scaleX);
    field("scaleY", &item::ItemDefinition::scaleY);
    field("scaleZ", &item::ItemDefinition::scaleZ);
    field("ambient", &item::ItemDefinition::ambient);
    field("contrast", &item::ItemDefinition::contrast);
    field("team", &item::ItemDefinition::team);
}

template<class Visit>
void members(const location::LocationModel*, Visit field) {
    field("id", &location::LocationModel::id);
    field("type", &location::LocationModel::type);
}

template<class Visit>
void members(const location::LocationRecolor*, Visit field) {
    field("source", &location::LocationRecolor::source);
    field("destination", &location::LocationRecolor::destination);
}

template<class Visit>
void members(const location::LocationDefinition*, Visit field) {
    field("name", &location::LocationDefinition::name);
    field("description", &location::LocationDefinition::description);
    field("models", &location::LocationDefinition::models);
    field("recolors", &location::LocationDefinition::recolors);
    field("width", &location::LocationDefinition::width);
    field("length", &location::LocationDefinition::length);
    field("solid", &location::LocationDefinition::solid);
    field("impenetrable", &location::LocationDefinition::impenetrable);
    field("contouredGround", &location::LocationDefinition::contouredGround);
    field("nonFlatShading", &location::LocationDefinition::nonFlatShading);
    field("modelClipped", &location::LocationDefinition::modelClipped);
    field("rotated", &location::LocationDefinition::rotated);
    field("castsShadow", &location::LocationDefinition::castsShadow);
    field("obstructsGround", &location::LocationDefinition::obstructsGround);
    field("hollow", &location::LocationDefinition::hollow);
    field("interactionType", &location::LocationDefinition::interactionType);
    field("animationId", &location::LocationDefinition::animationId);
    field("decorDisplacement", &location::LocationDefinition::decorDisplacement);
    field("ambient", &location::LocationDefinition::ambient);
    field("contrast", &location::LocationDefinition::contrast);
    field("actions", &location::LocationDefinition::actions);
    field("mapFunctionId", &location::LocationDefinition::mapFunctionId);
    field("mapSceneId", &location::LocationDefinition::mapSceneId);
    field("scaleX", &location::LocationDefinition::scaleX);
    field("scaleY", &location::LocationDefinition::scaleY);
    field("scaleZ", &location::LocationDefinition::scaleZ);
    field("offsetX", &location::LocationDefinition::offsetX);
    field("offsetY", &location::LocationDefinition::offsetY);
    field("offsetZ", &location::LocationDefinition::offsetZ);
    field("surroundings", &location::LocationDefinition::surroundings);
    field("supportItems", &location::LocationDefinition::supportItems);
    field("morphVarbitId", &location::LocationDefinition::morphVarbitId);
    field("morphVarpId", &location::LocationDefinition::morphVarpId);
    field("morphIds", &location::LocationDefinition::morphIds);
    field("morphFallbackId", &location::LocationDefinition::morphFallbackId);
}

template<class Visit>
void members(const message::MessageDefinition*, Visit) {}

template<class Visit>
void members(const message_animation::MessageAnimationDefinition*, Visit) {}

template<class Visit>
void members(const npc::NpcRecolor*, Visit field) {
    field("source", &npc::NpcRecolor::source);
    field("destination", &npc::NpcRecolor::destination);
}

template<class Visit>
void members(const npc::NpcDefinition*, Visit field) {
    field("name", &npc::NpcDefinition::name);
    field("description", &npc::NpcDefinition::description);
    field("modelIds", &npc::NpcDefinition::modelIds);
    field("headModelIds", &npc::NpcDefinition::headModelIds);
    field("recolors", &npc::NpcDefinition::recolors);
    field("size", &npc::NpcDefinition::size);
    field("idleAnimationId", &npc::NpcDefinition::idleAnimationId);
    field("walkAnimationId", &npc::NpcDefinition::walkAnimationId);
    field("turnAroundAnimationId", &npc::NpcDefinition::turnAroundAnimationId);
    field("turnRightAnimationId", &npc::NpcDefinition::turnRightAnimationId);
    field("turnLeftAnimationId", &npc::NpcDefinition::turnLeftAnimationId);
    field("actions", &npc::NpcDefinition::actions);
    field("visibleOnMinimap", &npc::NpcDefinition::visibleOnMinimap);
    field("renderPriority", &npc::NpcDefinition::renderPriority);
    field("clickable", &npc::NpcDefinition::clickable);
    field("combatLevel", &npc::NpcDefinition::combatLevel);
    field("headIconId", &npc::NpcDefinition::headIconId);
    field("scaleX", &npc::NpcDefinition::scaleX);
    field("scaleY", &npc::NpcDefinition::scaleY);
    field("ambient", &npc::NpcDefinition::ambient);
    field("contrast", &npc::NpcDefinition::contrast);
    field("rotationSpeed", &npc::NpcDefinition::rotationSpeed);
    field("additionalModelIds", &npc::NpcDefinition::additionalModelIds);
    field("morphVarbitId", &npc::NpcDefinition::morphVarbitId);
    field("morphVarpId", &npc::NpcDefinition::morphVarpId);
    field("morphIds", &npc::NpcDefinition::morphIds);
    field("hasMorphFallback", &npc::NpcDefinition::hasMorphFallback);
}

template<class Visit>
void members(const parameter::ParameterDefinition*, Visit field) {
    field("type", &parameter::ParameterDefinition::type);
    field("defaultInteger", &parameter::ParameterDefinition::defaultInteger);
    field("defaultString", &parameter::ParameterDefinition::defaultString);
    field("autoDisable", &parameter::ParameterDefinition::autoDisable);
}

template<class Visit>
void members(const sequence::SequenceFrameReference*, Visit field) {
    field("primaryFrameId", &sequence::SequenceFrameReference::primaryFrameId);
    field("secondaryFrameId", &sequence::SequenceFrameReference::secondaryFrameId);
    field("duration", &sequence::SequenceFrameReference::duration);
}

template<class Visit>
void members(const sequence::SequenceDefinition*, Visit field) {
    field("frames", &sequence::SequenceDefinition::frames);
    field("frameStep", &sequence::SequenceDefinition::frameStep);
    field("interleaveOrder", &sequence::SequenceDefinition::interleaveOrder);
    field("stretches", &sequence::SequenceDefinition::stretches);
    field("priority", &sequence::SequenceDefinition::priority);
    field("shieldItemId", &sequence::SequenceDefinition::shieldItemId);
    field("weaponItemId", &sequence::SequenceDefinition::weaponItemId);
    field("maximumLoops", &sequence::SequenceDefinition::maximumLoops);
    field("animatingPrecedence", &sequence::SequenceDefinition::animatingPrecedence);
    field("walkingPrecedence", &sequence::SequenceDefinition::walkingPrecedence);
    field("replayMode", &sequence::SequenceDefinition::replayMode);
    field("packedData", &sequence::SequenceDefinition::packedData);
}

template<class Visit>
void members(const spot_animation::SpotAnimationDefinition*, Visit field) {
    field("modelId", &spot_animation::SpotAnimationDefinition::modelId);
    field("sequenceId", &spot_animation::SpotAnimationDefinition::sequenceId);
    field("scaleX", &spot_animation::SpotAnimationDefinition::scaleX);
    field("scaleY", &spot_animation::SpotAnimationDefinition::scaleY);
    field("rotation", &spot_animation::SpotAnimationDefinition::rotation);
    field("ambient", &spot_animation::SpotAnimationDefinition::ambient);
    field("contrast", &spot_animation::SpotAnimationDefinition::contrast);
    field("recolorSources", &spot_animation::SpotAnimationDefinition::recolorSources);
    field("recolorDestinations", &spot_animation::SpotAnimationDefinition::recolorDestinations);
}

template<class Visit>
void members(const varbit::VarbitDefinition*, Visit field) {
    field("varpId", &varbit::VarbitDefinition::varpId);
    field("leastSignificantBit", &varbit::VarbitDefinition::leastSignificantBit);
    field("mostSignificantBit", &varbit::VarbitDefinition::mostSignificantBit);
    field("tracked", &varbit::VarbitDefinition::tracked);
    field("opcode3Value", &varbit::VarbitDefinition::opcode3Value);
    field("opcode4Value", &varbit::VarbitDefinition::opcode4Value);
    field("name", &varbit::VarbitDefinition::name);
}

template<class Visit>
void members(const varp::VarpDefinition*, Visit field) {
    field("opcode1Value", &varp::VarpDefinition::opcode1Value);
    field("opcode2Value", &varp::VarpDefinition::opcode2Value);
    field("tracked", &varp::VarpDefinition::tracked);
    field("persistent", &varp::VarpDefinition::persistent);
    field("clientCode", &varp::VarpDefinition::clientCode);
    field("opcode6Flag", &varp::VarpDefinition::opcode6Flag);
    field("opcode7Value", &varp::VarpDefinition::opcode7Value);
    field("active", &varp::VarpDefinition::active);
    field("mode", &varp::VarpDefinition::mode);
    field("name", &varp::VarpDefinition::name);
    field("opcode12Value", &varp::VarpDefinition::opcode12Value);
}

template<class T, class Visit>
std::size_t fields(T& value, Visit visit) {
    std::size_t index = 0;
    members(&value, [&](const char* name, auto member) { visit(index++, name, member); });
    return index;
}

template<class T> void readValue(const Json& node, T& value);
template<class T> Json writeValue(T value);
template<class T> void readValue(const Json&, std::optional<T>&);
template<class T, std::size_t Size> void readValue(const Json&, std::array<T, Size>&);
template<class T> void readValue(const Json&, std::vector<T>&);
template<class T> Json writeValue(const std::optional<T>&);
template<class T, std::size_t Size> Json writeValue(const std::array<T, Size>&);
template<class T> Json writeValue(const std::vector<T>&);

template<class T> void readValue(const Json& node, std::optional<T>& value) {
    if (node.is_null()) {
        value.reset();
    } else {
        T entry{};
        readValue(node, entry);
        value = std::move(entry);
    }
}

template<class T, std::size_t Size> void readValue(const Json& node, std::array<T, Size>& value) {
    if (!node.is_array() || node.size() != Size) invalid("Invalid fixed-size definition array");
    for (std::size_t index = 0; index < Size; ++index) readValue(node[index], value[index]);
}

template<class T> void readValue(const Json& node, std::vector<T>& value) {
    if (!node.is_array() || node.size() > 65535) invalid("Invalid definition array");
    std::vector<T> entries(node.size());
    for (std::size_t index = 0; index < entries.size(); ++index) readValue(node[index], entries[index]);
    value = std::move(entries);
}

template<class T> Json writeValue(const std::optional<T>& value) {
    return value ? writeValue(*value) : Json(nullptr);
}

template<class T> Json writeArray(const T& range) {
    auto result = Json::array();
    for (const auto& entry : range) result.push_back(writeValue(entry));
    return result;
}

template<class T, std::size_t Size> Json writeValue(const std::array<T, Size>& value) {
    return writeArray(value);
}
template<class T> Json writeValue(const std::vector<T>& value) {
    return writeArray(value);
}

template<class T> void readObject(const Json& node, T& value, bool requireAll) {
    if (!node.is_object()) invalid("Expected an object of definition fields");
    std::size_t matched = 0;
    fields(value, [&](std::size_t, const char* name, auto member) {
        if (const auto found = node.find(name); found != node.end()) {
            try {
                readValue(*found, value.*member);
            } catch (const ForgeError& error) {
                invalid(std::string(name) + ": " + error.what());
            }
            ++matched;
        } else if (requireAll) {
            invalid(std::string("Missing definition field ") + name);
        }
    });
    if (matched != node.size()) invalid("Unknown definition field");
}

template<class T> void readValue(const Json& node, T& value) {
    if constexpr (std::is_same_v<T, bool>) {
        if (!node.is_boolean()) invalid("Expected a boolean");
        value = node.get<bool>();
    } else if constexpr (std::is_same_v<T, std::string>) {
        value = nativeText(node);
    } else if constexpr (std::is_same_v<T, char>) {
        const auto bytes = nativeText(node);
        if (bytes.size() != 1) invalid("Expected one native character");
        value = bytes.front();
    } else if constexpr (std::is_enum_v<T>) {
        std::underlying_type_t<T> number;
        readValue(node, number);
        value = static_cast<T>(number);
    } else if constexpr (std::is_integral_v<T>) {
        if (!node.is_number_integer()) invalid("Expected an integer");
        if (node.is_number_unsigned()) {
            const auto number = node.get<std::uint64_t>();
            if (number > static_cast<std::uint64_t>(std::numeric_limits<T>::max())) invalid("Integer outside native range");
            value = static_cast<T>(number);
        } else {
            const auto number = node.get<std::int64_t>();
            if (number < std::numeric_limits<T>::min() || number > std::numeric_limits<T>::max()) invalid("Integer outside native range");
            value = static_cast<T>(number);
        }
    } else {
        readObject(node, value, true);
    }
}

template<class T> Json writeValue(T value) {
    if constexpr (std::is_same_v<T, std::string>) {
        return utf8(value);
    } else if constexpr (std::is_same_v<T, char>) {
        return utf8(std::string_view(&value, 1));
    } else if constexpr (std::is_enum_v<T>) {
        return static_cast<std::underlying_type_t<T>>(value);
    } else if constexpr (std::is_integral_v<T>) {
        return value;
    } else {
        auto result = Json::object();
        fields(value, [&](std::size_t, const char* name, auto member) { result[name] = writeValue(value.*member); });
        return result;
    }
}

}

Json definitionFields(const DefinitionDraft& draft) {
    return std::visit([](const auto& value) { return writeValue(value); }, draft);
}

DefinitionDraft emptyDefinition(DefinitionFamily family) {
    switch (family) {
    case DefinitionFamily::Floor: return floor::FloorDefinition{};
    case DefinitionFamily::IdentityKit: return identity_kit::IdentityKitDefinition{};
    case DefinitionFamily::Item: return item::ItemDefinition{};
    case DefinitionFamily::Location: return location::LocationDefinition{};
    case DefinitionFamily::Message: return message::MessageDefinition{};
    case DefinitionFamily::MessageAnimation: return message_animation::MessageAnimationDefinition{};
    case DefinitionFamily::Npc: return npc::NpcDefinition{};
    case DefinitionFamily::Parameter: return parameter::ParameterDefinition{};
    case DefinitionFamily::Sequence: return sequence::SequenceDefinition{};
    case DefinitionFamily::SpotAnimation: return spot_animation::SpotAnimationDefinition{};
    case DefinitionFamily::Varbit: return varbit::VarbitDefinition{};
    case DefinitionFamily::Varp: return varp::VarpDefinition{};
    }
    throw ForgeError(ErrorKind::Target, "Unknown definition family");
}

void applyDefinitionCommand(DefinitionDraft& draft, const DefinitionCommand& command) {
    if (command.values.index() != draft.index()) invalid("Definition edit has the wrong family");
    if (!command.fields) {
        draft = command.values;
        return;
    }
    std::visit([&](auto& value) {
        using Definition = std::remove_cvref_t<decltype(value)>;
        const auto& incoming = std::get<Definition>(command.values);
        const auto fieldCount = fields(value, [&](std::size_t index, const char*, auto member) {
            if (command.fields->test(index)) value.*member = incoming.*member;
        });
        if ((*command.fields >> fieldCount).any()) invalid("Definition edit selects an unknown field");
    }, draft);
}

Json definitionFields(const DefinitionCommand& command) {
    if (!command.fields) return definitionFields(command.values);
    return std::visit([&](const auto& value) {
        auto result = Json::object();
        const auto fieldCount = fields(value, [&](std::size_t index, const char* name, auto member) {
            if (command.fields->test(index)) result[name] = writeValue(value.*member);
        });
        if ((*command.fields >> fieldCount).any()) invalid("Definition edit selects an unknown field");
        return result;
    }, command.values);
}

DefinitionCommand parseDefinitionFields(DefinitionFamily family, const Json& node) {
    if (!node.is_object()) invalid("Expected an object of definition fields");
    DefinitionCommand command{emptyDefinition(family), std::bitset<64>{}};
    std::visit([&](auto& value) {
        fields(value, [&](std::size_t index, const char* name, auto member) {
            if (const auto found = node.find(name); found != node.end()) {
                try {
                    readValue(*found, value.*member);
                } catch (const ForgeError& error) {
                    invalid(std::string(name) + ": " + error.what());
                }
                command.fields->set(index);
            }
        });
    }, command.values);
    if (command.fields->count() != node.size()) {
        const auto known = definitionFields(command.values);
        for (const auto& [name, value] : node.items()) {
            if (!known.contains(name)) invalid("Unknown definition field " + name);
        }
    }
    return command;
}

DefinitionCommand parseDefinitionFieldText(DefinitionFamily family, std::string_view text) {
    if (text.size() > 1024 * 1024) invalid("Definition field input exceeds 1 MiB");
    try {
        std::vector<std::unordered_set<std::string>> members;
        auto result = Json::parse(text.begin(), text.end(), [&](int depth, auto event, Json& value) {
            if (depth > 12) invalid("Definition field nesting exceeds the limit");
            if (event == Json::parse_event_t::object_start) members.emplace_back();
            if (event == Json::parse_event_t::object_end) members.pop_back();
            if (event == Json::parse_event_t::key && !members.back().insert(value.get<std::string>()).second)
                invalid("Duplicate definition field");
            return true;
        });
        return parseDefinitionFields(family, result);
    } catch (const Json::exception& error) {
        invalid(error.what());
    }
}

}
