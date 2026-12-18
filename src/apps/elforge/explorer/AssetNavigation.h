#pragma once

#include "explorer/CacheExplorerState.h"
#include "relationship/AssetIdentity.h"

#include <limits>
#include <optional>

namespace eld::elforge::assetnav {

using K = eld::asset::AssetKind;
using T = CacheTreeNodeType;
using Identity = eld::asset::AssetIdentity;

template<class Node>
std::optional<Identity> identity(const Node& node) {
    K kind;
    int id = node.definitionId;

    switch (node.type) {
        case T::Npc: kind = K::Npc; break;
        case T::Location: kind = K::Location; break;
        case T::Item: kind = K::Item; break;
        case T::SpotAnimation: kind = K::SpotAnimation; break;
        case T::Widget: kind = K::Widget; break;
        case T::Sequence: kind = K::Sequence; break;
        case T::IdentityKit: kind = K::IdentityKit; break;
        case T::Floor: kind = K::Floor; break;
        case T::Parameter: kind = K::Parameter; break;
        case T::Varbit: kind = K::Varbit; break;
        case T::Varp: kind = K::Varp; break;
        case T::Message: kind = K::Message; break;
        case T::MessageAnimation:
            kind = K::MessageAnimation; break;

        case T::MapRegion:
            kind = K::Region;
            id = node.regionId;
            break;

        case T::Model:
            kind = K::Model;
            id = node.fileId;
            break;

        case T::Texture:
            kind = K::Texture;
            id = node.fileId;
            break;

        case T::Animation:
            kind = K::FrameSet;
            id = node.fileId;
            break;

        case T::Midi:
            kind = K::Midi;
            id = node.fileId;
            break;

        case T::Font:
            kind = K::Font;
            id = node.fileId;
            break;

        case T::Sprite:
            kind = node.archiveId == 1
                ? K::TitleSprite : K::Sprite;
            id = node.fileId;
            break;

        default:
            return std::nullopt;
    }

    if (id < 0 ||
        id > std::numeric_limits<std::uint16_t>::max())
        return std::nullopt;

    return Identity{kind,static_cast<std::uint16_t>(id)};
}

inline const CacheTreeNode* find(
    const CacheTreeNode& node,
    Identity target) {

    if (identity(node) == target)
        return &node;

    for (const auto& child : node.children) {
        if (const auto* found = find(child,target))
            return found;
    }

    return nullptr;
}

inline CacheSelection selection(const CacheTreeNode& node) {
    CacheSelection s;

    s.type = node.type;
    s.label = node.label;
    s.key = node.key;
    s.name = node.name;
    s.frameId = node.frameId;
    s.definitionId = node.definitionId;
    s.regionId = node.regionId;
    s.terrainFileId = node.terrainFileId;
    s.locationFileId = node.locationFileId;
    s.indexId = node.indexId;
    s.archiveId = node.archiveId;
    s.fileId = node.fileId;

    return s;
}

} // namespace eld::elforge::assetnav
