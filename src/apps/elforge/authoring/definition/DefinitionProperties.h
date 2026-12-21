#pragma once

#include <initializer_list>
#include <span>
#include <optional>
#include <string>
#include <string_view>
#include <cctype>
#include "definition/DefinitionCommand.h"
#include "explorer/tree/CacheTreeNode.h"

namespace eld::elforge {

enum class DefinitionPropertyGroup { Identity, Appearance, Animation, Gameplay };
struct DefinitionProperty {
    std::string_view field;
    DefinitionPropertyGroup group;
    std::initializer_list<unsigned> opcodes;
};

// Native opcode references describe whole encoded records. The Forge
// DefinitionFields schema remains authoritative for all values and constraints.
inline std::span<const DefinitionProperty> definitionProperties(eld::forge::DefinitionFamily family) {
    using F = eld::forge::DefinitionFamily;
    using G = DefinitionPropertyGroup;
    static const DefinitionProperty npc[] = {
        {"name",G::Identity,{2}},
        {"description",G::Identity,{3}},
        {"size",G::Identity,{12}},
        {"combatLevel",G::Identity,{95}},
        {"headIconId",G::Identity,{102}},
        {"modelIds",G::Appearance,{1}},
        {"headModelIds",G::Appearance,{60}},
        {"additionalModelIds",G::Appearance,{90,91,92}},
        {"recolors",G::Appearance,{40}},
        {"scaleX",G::Appearance,{97}},
        {"scaleY",G::Appearance,{98}},
        {"ambient",G::Appearance,{100}},
        {"contrast",G::Appearance,{101}},
        {"renderPriority",G::Appearance,{99}},
        {"idleAnimationId",G::Animation,{13}},
        {"walkAnimationId",G::Animation,{14,17}},
        {"turnAroundAnimationId",G::Animation,{17}},
        {"turnRightAnimationId",G::Animation,{17}},
        {"turnLeftAnimationId",G::Animation,{17}},
        {"rotationSpeed",G::Animation,{103}},
        {"actions",G::Gameplay,{30,31,32,33,34}},
        {"visibleOnMinimap",G::Gameplay,{93}},
        {"clickable",G::Gameplay,{107}},
        {"morphVarbitId",G::Gameplay,{106,118}},
        {"morphVarpId",G::Gameplay,{106,118}},
        {"morphIds",G::Gameplay,{106,118}},
        {"hasMorphFallback",G::Gameplay,{118}},
    };
    static const DefinitionProperty location[] = {
        {"name",G::Identity,{2}},
        {"description",G::Identity,{3}},
        {"width",G::Identity,{14}},
        {"length",G::Identity,{15}},
        {"models",G::Appearance,{1,5}},
        {"recolors",G::Appearance,{40}},
        {"scaleX",G::Appearance,{65}},
        {"scaleY",G::Appearance,{66}},
        {"scaleZ",G::Appearance,{67}},
        {"offsetX",G::Appearance,{70}},
        {"offsetY",G::Appearance,{71}},
        {"offsetZ",G::Appearance,{72}},
        {"rotated",G::Appearance,{62}},
        {"ambient",G::Appearance,{29}},
        {"contrast",G::Appearance,{39}},
        {"nonFlatShading",G::Appearance,{22}},
        {"castsShadow",G::Appearance,{64}},
        {"mapFunctionId",G::Appearance,{60}},
        {"mapSceneId",G::Appearance,{68}},
        {"animationId",G::Animation,{24}},
        {"solid",G::Gameplay,{17}},
        {"impenetrable",G::Gameplay,{18}},
        {"contouredGround",G::Gameplay,{21}},
        {"modelClipped",G::Gameplay,{23}},
        {"obstructsGround",G::Gameplay,{73}},
        {"hollow",G::Gameplay,{74}},
        {"interactionType",G::Gameplay,{19}},
        {"decorDisplacement",G::Gameplay,{28}},
        {"actions",G::Gameplay,{30,31,32,33,34}},
        {"surroundings",G::Gameplay,{69}},
        {"supportItems",G::Gameplay,{75}},
        {"morphVarbitId",G::Gameplay,{77,92}},
        {"morphVarpId",G::Gameplay,{77,92}},
        {"morphIds",G::Gameplay,{77,92}},
        {"morphFallbackId",G::Gameplay,{92}},
    };
    static const DefinitionProperty item[] = {
        {"name",G::Identity,{2}},
        {"description",G::Identity,{3}},
        {"inventoryModelId",G::Appearance,{1}},
        {"maleModelIds",G::Appearance,{23,24,78}},
        {"femaleModelIds",G::Appearance,{25,26,79}},
        {"maleHeadModelIds",G::Appearance,{90,92}},
        {"femaleHeadModelIds",G::Appearance,{91,93}},
        {"maleModelOffset",G::Appearance,{23}},
        {"femaleModelOffset",G::Appearance,{25}},
        {"recolors",G::Appearance,{40}},
        {"scaleX",G::Appearance,{110}},
        {"scaleY",G::Appearance,{111}},
        {"scaleZ",G::Appearance,{112}},
        {"ambient",G::Appearance,{113}},
        {"contrast",G::Appearance,{114}},
        {"zoom",G::Appearance,{4}},
        {"rotationX",G::Appearance,{5}},
        {"rotationY",G::Appearance,{6}},
        {"rotationZ",G::Appearance,{95}},
        {"offsetX",G::Appearance,{7}},
        {"offsetY",G::Appearance,{8}},
        {"opcode10Value",G::Gameplay,{10}},
        {"stackable",G::Gameplay,{11}},
        {"value",G::Gameplay,{12}},
        {"wearPosition",G::Gameplay,{13}},
        {"wearPosition2",G::Gameplay,{14}},
        {"wearPosition3",G::Gameplay,{27}},
        {"membersOnly",G::Gameplay,{16}},
        {"groundActions",G::Gameplay,{30,31,32,33,34}},
        {"inventoryActions",G::Gameplay,{35,36,37,38,39}},
        {"noteItemId",G::Gameplay,{97}},
        {"noteTemplateId",G::Gameplay,{98}},
        {"stackVariants",G::Gameplay,{100,101,102,103,104,105,106,107,108,109}},
        {"team",G::Gameplay,{115}},
    };
    static const DefinitionProperty floor[] = {
        {"name",G::Identity,{6}},
        {"rgb",G::Appearance,{1}},
        {"textureId",G::Appearance,{2}},
        {"secondaryRgb",G::Appearance,{7}},
        {"overlay",G::Appearance,{3}},
        {"occlude",G::Appearance,{5}},
    };
    static const DefinitionProperty identitykit[] = {
        {"bodyPartId",G::Identity,{1}},
        {"selectable",G::Identity,{3}},
        {"modelIds",G::Appearance,{2}},
        {"recolorSources",G::Appearance,{40,41,42,43,44,45,46,47,48,49}},
        {"recolorDestinations",G::Appearance,{50,51,52,53,54,55,56,57,58,59}},
        {"headModelIds",G::Appearance,{60,61,62,63,64}},
    };
    static const DefinitionProperty parameter[] = {
        {"type",G::Identity,{1}},
        {"defaultInteger",G::Identity,{2}},
        {"defaultString",G::Identity,{5}},
        {"autoDisable",G::Identity,{4}},
    };
    static const DefinitionProperty sequence[] = {
        {"frames",G::Animation,{1}},
        {"frameStep",G::Animation,{2}},
        {"interleaveOrder",G::Animation,{3}},
        {"stretches",G::Animation,{4}},
        {"priority",G::Animation,{5}},
        {"shieldItemId",G::Animation,{6}},
        {"weaponItemId",G::Animation,{7}},
        {"maximumLoops",G::Animation,{8}},
        {"animatingPrecedence",G::Animation,{9}},
        {"walkingPrecedence",G::Animation,{10}},
        {"replayMode",G::Animation,{11}},
        {"packedData",G::Animation,{12}},
    };
    static const DefinitionProperty spotanimation[] = {
        {"modelId",G::Appearance,{1}},
        {"scaleX",G::Appearance,{4}},
        {"scaleY",G::Appearance,{5}},
        {"rotation",G::Appearance,{6}},
        {"ambient",G::Appearance,{7}},
        {"contrast",G::Appearance,{8}},
        {"recolorSources",G::Appearance,{40,41,42,43,44,45,46,47,48,49}},
        {"recolorDestinations",G::Appearance,{50,51,52,53,54,55,56,57,58,59}},
        {"sequenceId",G::Animation,{2}},
    };
    static const DefinitionProperty varbit[] = {
        {"name",G::Identity,{10}},
        {"varpId",G::Identity,{1}},
        {"leastSignificantBit",G::Identity,{1}},
        {"mostSignificantBit",G::Identity,{1}},
        {"tracked",G::Identity,{2}},
        {"opcode3Value",G::Identity,{3}},
        {"opcode4Value",G::Identity,{4}},
    };
    static const DefinitionProperty varp[] = {
        {"name",G::Identity,{10}},
        {"opcode1Value",G::Identity,{1}},
        {"opcode2Value",G::Identity,{2}},
        {"tracked",G::Identity,{3}},
        {"persistent",G::Identity,{4}},
        {"clientCode",G::Identity,{5}},
        {"opcode6Flag",G::Identity,{6}},
        {"opcode7Value",G::Identity,{7}},
        {"active",G::Identity,{8,11}},
        {"mode",G::Identity,{8,13}},
        {"opcode12Value",G::Identity,{12}},
    };
    switch (family) {
    case F::Npc: return npc;
    case F::Location: return location;
    case F::Item: return item;
    case F::Floor: return floor;
    case F::IdentityKit: return identitykit;
    case F::Parameter: return parameter;
    case F::Sequence: return sequence;
    case F::SpotAnimation: return spotanimation;
    case F::Varbit: return varbit;
    case F::Varp: return varp;
    default: return {};
    }
}

inline std::optional<eld::forge::DefinitionFamily> editableDefinitionFamily(CacheTreeNodeType type) {
    using F = eld::forge::DefinitionFamily;
    switch (type) {
    case CacheTreeNodeType::Npc: return F::Npc;
    case CacheTreeNodeType::Location: return F::Location;
    case CacheTreeNodeType::Item: return F::Item;
    case CacheTreeNodeType::Floor: return F::Floor;
    case CacheTreeNodeType::IdentityKit: return F::IdentityKit;
    case CacheTreeNodeType::Parameter: return F::Parameter;
    case CacheTreeNodeType::Sequence: return F::Sequence;
    case CacheTreeNodeType::SpotAnimation: return F::SpotAnimation;
    case CacheTreeNodeType::Varbit: return F::Varbit;
    case CacheTreeNodeType::Varp: return F::Varp;
    default: return std::nullopt;
    }
}

inline std::string propertyLabel(std::string_view field) {
    std::string result;
    for (char ch : field) {
        const auto c = static_cast<unsigned char>(ch);
        if (!result.empty() && std::isupper(c)) result += ' ';
        result += result.empty() ? static_cast<char>(std::toupper(c)) : ch;
    }
    return result;
}

} // namespace eld::elforge
