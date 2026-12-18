#pragma once

#include "relationship/AssetReference.h"

namespace eld::asset {

class Assets;

struct TextureUsage {
    AssetIdentity texture;
    std::vector<AssetReference> components;
    ReferenceStatus status = ReferenceStatus::Unchecked;
    std::string diagnostic;
};

struct NativeRecolor {
    std::size_t ordinal;
    std::optional<std::uint16_t> source;
    std::optional<std::uint16_t> destination;
};

struct AssetAppearanceResult {
    AssetIdentity source;
    ReferenceStatus status = ReferenceStatus::Unchecked;
    std::vector<AssetReference> components;
    std::vector<TextureUsage> textures;
    std::vector<NativeRecolor> recolors;
    std::vector<std::string> diagnostics;
    bool complete = false;
};

class AssetAppearance {
public:
    explicit AssetAppearance(const Assets& assets)
        : assets_(assets) {}

    AssetAppearanceResult inspect(AssetIdentity source) const;

private:
    const Assets& assets_;
};

} // namespace eld::asset
