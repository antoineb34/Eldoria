#pragma once

#include "relationship/AssetReference.h"

namespace eld::asset {

class Assets;

// Read-only queries over the existing native stores.
// No independent asset cache or persistent graph.
class AssetRelationships {
public:
    explicit AssetRelationships(const Assets& assets)
        : assets_(assets) {}

    AssetRelationshipsResult direct(
        AssetIdentity source,
        bool resolveTargets = false) const;

    ReferenceStatus resolve(
        AssetIdentity target,
        std::string* diagnostic = nullptr) const;

private:
    const Assets& assets_;
};

} // namespace eld::asset
