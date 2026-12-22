#pragma once

#include "explorer/CacheSelection.h"

namespace eld::elforge {

// The native inspector remains available beside each primary surface.
// Definitions can acquire a visual preview when a reference is filled in.
enum class NativeContent { Browser, Bytes, Record, Visual };

constexpr NativeContent nativeContent(CacheTreeNodeType type) {
    using Type = CacheTreeNodeType;
    switch (type) {
    case Type::Root:
    case Type::Index:
    case Type::Archive:
    case Type::DefinitionGroup:
        return NativeContent::Browser;
    case Type::File:
    case Type::ArchiveFile:
        return NativeContent::Bytes;
    case Type::Floor:
    case Type::IdentityKit:
    case Type::Location:
    case Type::Npc:
    case Type::Item:
    case Type::Sequence:
    case Type::SpotAnimation:
    case Type::Varp:
    case Type::Varbit:
    case Type::Parameter:
    case Type::Message:
    case Type::MessageAnimation:
        return NativeContent::Record;
    case Type::Model:
    case Type::Animation:
    case Type::Texture:
    case Type::Sprite:
    case Type::SpriteFrame:
    case Type::Image:
    case Type::Font:
    case Type::Widget:
    case Type::Midi:
    case Type::MapRegion:
        return NativeContent::Visual;
    }
    return NativeContent::Bytes;
}

// Walk only the selected index, archive and group. Never scan the thousands
// of individual model or definition nodes on each frame.
inline const CacheTreeNode* selectedContainer(const CacheTreeNode& root, const CacheSelection& selection) {
    using Type = CacheTreeNodeType;
    if (selection.key.empty() || nativeContent(selection.type) != NativeContent::Browser) return nullptr;
    if (selection.type == Type::Root) return root.key == selection.key ? &root : nullptr;
    for (const auto& index : root.children) {
        if (index.indexId != selection.indexId || index.type != Type::Index) continue;
        if (selection.type == Type::Index) return index.key == selection.key ? &index : nullptr;
        for (const auto& archive : index.children) {
            if (archive.type != Type::Archive || archive.archiveId != selection.archiveId) continue;
            if (selection.type == Type::Archive)
                return archive.key == selection.key ? &archive : nullptr;
            for (const auto& group : archive.children)
                if (group.type == Type::DefinitionGroup && group.key == selection.key) return &group;
            return nullptr;
        }
        return nullptr;
    }
    return nullptr;
}

} // namespace eld::elforge
