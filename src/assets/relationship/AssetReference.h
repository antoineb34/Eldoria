#pragma once

#include "relationship/AssetIdentity.h"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace eld::asset {

enum class ReferenceOrigin {
    Native,
    Derived,
    Presentation
};

enum class ReferenceRole {
    BodyModel,
    HeadModel,
    AdditionalModel,
    InventoryModel,
    MaleModel,
    FemaleModel,
    MaleHeadModel,
    FemaleHeadModel,
    LocationModel,
    EffectModel,
    Texture,

    IdleAnimation,
    WalkAnimation,
    TurnAroundAnimation,
    TurnLeftAnimation,
    TurnRightAnimation,
    Animation,

    PrimaryFrame,
    SecondaryFrame,
    ShieldOverride,
    WeaponOverride,
    OwningFrameSet,
    ContainedFrame,
    EmbeddedSkeleton,
    RegionLocation,
    UnderlayFloor,
    OverlayFloor,

    Morph,
    MorphFallback,
    MorphVarbit,
    MorphVarp,

    NoteItem,
    NoteTemplate,
    StackVariant,

    Variable,
    ChildWidget,
    ParentWidget,
    HoverWidget
};

enum class ReferenceStatus {
    Unchecked,
    Resolved,
    Missing,
    Invalid,
    Unsupported
};

struct AssetReference {
    AssetIdentity source;
    AssetIdentity target;

    ReferenceRole role;

    ReferenceOrigin origin = ReferenceOrigin::Native;

    // Position in the original native field, when applicable.
    std::optional<std::size_t> ordinal;

    // Native field name, not a display label.
    std::string field;

    ReferenceStatus status = ReferenceStatus::Unchecked;
    std::string diagnostic;
};

struct AssetRelationshipsResult {
    AssetIdentity source;
    ReferenceStatus status = ReferenceStatus::Unchecked;

    std::vector<AssetReference> references;
    std::string diagnostic;

    // False when some native reference fields are not
    // implemented or cannot yet be interpreted reliably.
    bool complete = false;
};

} // namespace eld::asset
