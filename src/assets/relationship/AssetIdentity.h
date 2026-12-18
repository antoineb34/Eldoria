#pragma once

#include <compare>
#include <cstdint>
#include <string_view>

namespace eld::asset {

enum class AssetKind : std::uint8_t {
    Npc,
    Location,
    Item,
    SpotAnimation,
    Region,
    Widget,

    Model,
    Texture,
    FrameSet,
    Frame,
    Skeleton,
    Sprite,
    TitleSprite,
    Font,
    Midi,

    Sequence,
    IdentityKit,
    Floor,
    Parameter,
    Varbit,
    Varp,
    Message,
    MessageAnimation,
    InvalidAppearanceSlot
};

struct AssetIdentity {
    AssetKind kind;
    // Skeleton identity is scoped to its owning frame set.
    // Its ID is the frame-set file ID, not a separate cache file.
    std::uint16_t id;

    auto operator<=>(const AssetIdentity&) const = default;
};

enum class AssetCategory {
    GameAsset,
    Primitive,
    GameData
};

constexpr AssetCategory category(AssetKind kind) {
    switch (kind) {
        case AssetKind::Npc:
        case AssetKind::Location:
        case AssetKind::Item:
        case AssetKind::SpotAnimation:
        case AssetKind::Region:
        case AssetKind::Widget:
            return AssetCategory::GameAsset;

        case AssetKind::Model:
        case AssetKind::Texture:
        case AssetKind::FrameSet:
        case AssetKind::Frame:
        case AssetKind::Skeleton:
        case AssetKind::Sprite:
        case AssetKind::TitleSprite:
        case AssetKind::Font:
        case AssetKind::Midi:
            return AssetCategory::Primitive;

        default:
            return AssetCategory::GameData;
    }
}

constexpr std::string_view assetKindName(AssetKind kind) {
    switch (kind) {
        case AssetKind::Npc: return "NPC";
        case AssetKind::Location: return "Location";
        case AssetKind::Item: return "Item";
        case AssetKind::SpotAnimation: return "Spot animation";
        case AssetKind::Region: return "Region";
        case AssetKind::Widget: return "Widget";
        case AssetKind::Model: return "Model";
        case AssetKind::Texture: return "Texture";
        case AssetKind::FrameSet: return "Frame set";
        case AssetKind::Frame: return "Frame";
        case AssetKind::Skeleton: return "Embedded skeleton";
        case AssetKind::Sprite: return "Sprite";
        case AssetKind::TitleSprite: return "Title sprite";
        case AssetKind::Font: return "Font";
        case AssetKind::Midi: return "MIDI";
        case AssetKind::Sequence: return "Sequence";
        case AssetKind::IdentityKit: return "Identity kit";
        case AssetKind::Floor: return "Floor";
        case AssetKind::Parameter: return "Parameter";
        case AssetKind::Varbit: return "Varbit";
        case AssetKind::Varp: return "Varp";
        case AssetKind::Message: return "Message";
        case AssetKind::MessageAnimation: return "Message animation";
        case AssetKind::InvalidAppearanceSlot: return "Invalid appearance slot";
    }

    return "Unknown";
}

} // namespace eld::asset
