#include "definition/DefinitionFields.h"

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
void fields(floor::FloorDefinition& value, Visit field) {
    field("rgb", value.rgb);
    field("textureId", value.textureId);
    field("secondaryRgb", value.secondaryRgb);
    field("overlay", value.overlay);
    field("occlude", value.occlude);
    field("name", value.name);
}

template<class Visit>
void fields(identity_kit::IdentityKitDefinition& value, Visit field) {
    field("bodyPartId", value.bodyPartId);
    field("selectable", value.selectable);
    field("modelIds", value.modelIds);
    field("recolorSources", value.recolorSources);
    field("recolorDestinations", value.recolorDestinations);
    field("headModelIds", value.headModelIds);
}

template<class Visit>
void fields(item::ItemRecolor& value, Visit field) {
    field("source", value.source);
    field("destination", value.destination);
}

template<class Visit>
void fields(item::ItemStackVariant& value, Visit field) {
    field("itemId", value.itemId);
    field("amount", value.amount);
}

template<class Visit>
void fields(item::ItemDefinition& value, Visit field) {
    field("name", value.name);
    field("description", value.description);
    field("inventoryModelId", value.inventoryModelId);
    field("zoom", value.zoom);
    field("rotationX", value.rotationX);
    field("rotationY", value.rotationY);
    field("rotationZ", value.rotationZ);
    field("offsetX", value.offsetX);
    field("offsetY", value.offsetY);
    field("opcode10Value", value.opcode10Value);
    field("stackable", value.stackable);
    field("value", value.value);
    field("membersOnly", value.membersOnly);
    field("wearPosition", value.wearPosition);
    field("wearPosition2", value.wearPosition2);
    field("wearPosition3", value.wearPosition3);
    field("groundActions", value.groundActions);
    field("inventoryActions", value.inventoryActions);
    field("recolors", value.recolors);
    field("maleModelIds", value.maleModelIds);
    field("femaleModelIds", value.femaleModelIds);
    field("maleModelOffset", value.maleModelOffset);
    field("femaleModelOffset", value.femaleModelOffset);
    field("maleHeadModelIds", value.maleHeadModelIds);
    field("femaleHeadModelIds", value.femaleHeadModelIds);
    field("noteItemId", value.noteItemId);
    field("noteTemplateId", value.noteTemplateId);
    field("stackVariants", value.stackVariants);
    field("scaleX", value.scaleX);
    field("scaleY", value.scaleY);
    field("scaleZ", value.scaleZ);
    field("ambient", value.ambient);
    field("contrast", value.contrast);
    field("team", value.team);
}

template<class Visit>
void fields(location::LocationModel& value, Visit field) {
    field("id", value.id);
    field("type", value.type);
}

template<class Visit>
void fields(location::LocationRecolor& value, Visit field) {
    field("source", value.source);
    field("destination", value.destination);
}

template<class Visit>
void fields(location::LocationDefinition& value, Visit field) {
    field("name", value.name);
    field("description", value.description);
    field("models", value.models);
    field("recolors", value.recolors);
    field("width", value.width);
    field("length", value.length);
    field("solid", value.solid);
    field("impenetrable", value.impenetrable);
    field("contouredGround", value.contouredGround);
    field("nonFlatShading", value.nonFlatShading);
    field("modelClipped", value.modelClipped);
    field("rotated", value.rotated);
    field("castsShadow", value.castsShadow);
    field("obstructsGround", value.obstructsGround);
    field("hollow", value.hollow);
    field("interactionType", value.interactionType);
    field("animationId", value.animationId);
    field("decorDisplacement", value.decorDisplacement);
    field("ambient", value.ambient);
    field("contrast", value.contrast);
    field("actions", value.actions);
    field("mapFunctionId", value.mapFunctionId);
    field("mapSceneId", value.mapSceneId);
    field("scaleX", value.scaleX);
    field("scaleY", value.scaleY);
    field("scaleZ", value.scaleZ);
    field("offsetX", value.offsetX);
    field("offsetY", value.offsetY);
    field("offsetZ", value.offsetZ);
    field("surroundings", value.surroundings);
    field("supportItems", value.supportItems);
    field("morphVarbitId", value.morphVarbitId);
    field("morphVarpId", value.morphVarpId);
    field("morphIds", value.morphIds);
    field("morphFallbackId", value.morphFallbackId);
}

template<class Visit>
void fields(message::MessageDefinition&, Visit) {}

template<class Visit>
void fields(message_animation::MessageAnimationDefinition&, Visit) {}

template<class Visit>
void fields(npc::NpcRecolor& value, Visit field) {
    field("source", value.source);
    field("destination", value.destination);
}

template<class Visit>
void fields(npc::NpcDefinition& value, Visit field) {
    field("name", value.name);
    field("description", value.description);
    field("modelIds", value.modelIds);
    field("headModelIds", value.headModelIds);
    field("recolors", value.recolors);
    field("size", value.size);
    field("idleAnimationId", value.idleAnimationId);
    field("walkAnimationId", value.walkAnimationId);
    field("turnAroundAnimationId", value.turnAroundAnimationId);
    field("turnRightAnimationId", value.turnRightAnimationId);
    field("turnLeftAnimationId", value.turnLeftAnimationId);
    field("actions", value.actions);
    field("visibleOnMinimap", value.visibleOnMinimap);
    field("renderPriority", value.renderPriority);
    field("clickable", value.clickable);
    field("combatLevel", value.combatLevel);
    field("headIconId", value.headIconId);
    field("scaleX", value.scaleX);
    field("scaleY", value.scaleY);
    field("ambient", value.ambient);
    field("contrast", value.contrast);
    field("rotationSpeed", value.rotationSpeed);
    field("additionalModelIds", value.additionalModelIds);
    field("morphVarbitId", value.morphVarbitId);
    field("morphVarpId", value.morphVarpId);
    field("morphIds", value.morphIds);
    field("hasMorphFallback", value.hasMorphFallback);
}

template<class Visit>
void fields(parameter::ParameterDefinition& value, Visit field) {
    field("type", value.type);
    field("defaultInteger", value.defaultInteger);
    field("defaultString", value.defaultString);
    field("autoDisable", value.autoDisable);
}

template<class Visit>
void fields(sequence::SequenceFrameReference& value, Visit field) {
    field("primaryFrameId", value.primaryFrameId);
    field("secondaryFrameId", value.secondaryFrameId);
    field("duration", value.duration);
}

template<class Visit>
void fields(sequence::SequenceDefinition& value, Visit field) {
    field("frames", value.frames);
    field("frameStep", value.frameStep);
    field("interleaveOrder", value.interleaveOrder);
    field("stretches", value.stretches);
    field("priority", value.priority);
    field("shieldItemId", value.shieldItemId);
    field("weaponItemId", value.weaponItemId);
    field("maximumLoops", value.maximumLoops);
    field("animatingPrecedence", value.animatingPrecedence);
    field("walkingPrecedence", value.walkingPrecedence);
    field("replayMode", value.replayMode);
    field("packedData", value.packedData);
}

template<class Visit>
void fields(spot_animation::SpotAnimationDefinition& value, Visit field) {
    field("modelId", value.modelId);
    field("sequenceId", value.sequenceId);
    field("scaleX", value.scaleX);
    field("scaleY", value.scaleY);
    field("rotation", value.rotation);
    field("ambient", value.ambient);
    field("contrast", value.contrast);
    field("recolorSources", value.recolorSources);
    field("recolorDestinations", value.recolorDestinations);
}

template<class Visit>
void fields(varbit::VarbitDefinition& value, Visit field) {
    field("varpId", value.varpId);
    field("leastSignificantBit", value.leastSignificantBit);
    field("mostSignificantBit", value.mostSignificantBit);
    field("tracked", value.tracked);
    field("opcode3Value", value.opcode3Value);
    field("opcode4Value", value.opcode4Value);
    field("name", value.name);
}

template<class Visit>
void fields(varp::VarpDefinition& value, Visit field) {
    field("opcode1Value", value.opcode1Value);
    field("opcode2Value", value.opcode2Value);
    field("tracked", value.tracked);
    field("persistent", value.persistent);
    field("clientCode", value.clientCode);
    field("opcode6Flag", value.opcode6Flag);
    field("opcode7Value", value.opcode7Value);
    field("active", value.active);
    field("mode", value.mode);
    field("name", value.name);
    field("opcode12Value", value.opcode12Value);
}

template<class Visit>
void fields(interface::WidgetCondition& value, Visit field) {
    field("comparison", value.comparison);
    field("value", value.value);
}

template<class Visit>
void fields(interface::WidgetScript& value, Visit field) {
    field("instructions", value.instructions);
}

template<class Visit>
void fields(interface::WidgetChild& value, Visit field) {
    field("id", value.id);
    field("x", value.x);
    field("y", value.y);
}

template<class Visit>
void fields(interface::WidgetSpriteSlot& value, Visit field) {
    field("slot", value.slot);
    field("x", value.x);
    field("y", value.y);
    field("sprite", value.sprite);
}

template<class Visit>
void fields(interface::WidgetDefinition& value, Visit field) {
    field("parentId", value.parentId);
    field("type", value.type);
    field("actionType", value.actionType);
    field("contentType", value.contentType);
    field("width", value.width);
    field("height", value.height);
    field("opacity", value.opacity);
    field("hoverId", value.hoverId);
    field("conditions", value.conditions);
    field("scripts", value.scripts);
    field("scrollHeight", value.scrollHeight);
    field("hidden", value.hidden);
    field("children", value.children);
    field("inventorySwap", value.inventorySwap);
    field("inventoryInterface", value.inventoryInterface);
    field("inventoryUsable", value.inventoryUsable);
    field("inventoryReplace", value.inventoryReplace);
    field("inventoryPaddingX", value.inventoryPaddingX);
    field("inventoryPaddingY", value.inventoryPaddingY);
    field("inventorySprites", value.inventorySprites);
    field("actions", value.actions);
    field("legacyTextValue", value.legacyTextValue);
    field("legacyTextFlag", value.legacyTextFlag);
    field("filled", value.filled);
    field("centeredText", value.centeredText);
    field("fontId", value.fontId);
    field("textShadow", value.textShadow);
    field("text", value.text);
    field("secondaryText", value.secondaryText);
    field("color", value.color);
    field("secondaryColor", value.secondaryColor);
    field("hoverColor", value.hoverColor);
    field("secondaryHoverColor", value.secondaryHoverColor);
    field("sprite", value.sprite);
    field("secondarySprite", value.secondarySprite);
    field("modelId", value.modelId);
    field("secondaryModelId", value.secondaryModelId);
    field("animationId", value.animationId);
    field("secondaryAnimationId", value.secondaryAnimationId);
    field("modelZoom", value.modelZoom);
    field("modelRotationX", value.modelRotationX);
    field("modelRotationY", value.modelRotationY);
    field("itemPaddingX", value.itemPaddingX);
    field("itemPaddingY", value.itemPaddingY);
    field("selectedAction", value.selectedAction);
    field("spellName", value.spellName);
    field("spellTargets", value.spellTargets);
    field("tooltip", value.tooltip);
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
    fields(value, [&](const char* name, auto& field) {
        if (const auto found = node.find(name); found != node.end()) {
            try {
                readValue(*found, field);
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
        fields(value, [&](const char* name, const auto& field) { result[name] = writeValue(field); });
        return result;
    }
}

}

Json definitionFields(const DefinitionDraft& draft) {
    return std::visit([](const auto& value) { return writeValue(value); }, draft);
}

void applyDefinitionFields(DefinitionDraft& draft, const Json& node) {
    std::visit([&](auto& value) { readObject(node, value, false); }, draft);
}

Json readDefinitionFields(std::string_view text) {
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
        if (!result.is_object()) invalid("Definition fields must be an object");
        return result;
    } catch (const Json::exception& error) {
        invalid(error.what());
    }
}

}
