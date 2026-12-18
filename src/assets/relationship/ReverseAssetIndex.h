#pragma once

#include "relationship/AssetRelationships.h"

#include <map>
#include <set>
#include <vector>

namespace eld::asset {

class ReverseAssetIndex {
public:
    void clear() {
        incoming_.clear();
        indexed_.clear();
        incomplete_.clear();
    }

    void add(const AssetRelationshipsResult& result) {
        if (!indexed_.insert(result.source).second)
            return;

        if (!result.complete ||
            result.status != ReferenceStatus::Resolved)
            incomplete_.insert(result.source);

        if (result.status != ReferenceStatus::Resolved)
            return;

        for (const auto& reference : result.references)
            incoming_[reference.target].push_back(reference);
    }

    const std::vector<AssetReference>& usedBy(
        AssetIdentity target) const {

        const auto found = incoming_.find(target);

        if (found != incoming_.end())
            return found->second;

        static const std::vector<AssetReference> empty;
        return empty;
    }

    std::size_t indexedCount() const {
        return indexed_.size();
    }

    std::size_t incompleteCount() const {
        return incomplete_.size();
    }

private:
    std::map<AssetIdentity,
             std::vector<AssetReference>> incoming_;

    std::set<AssetIdentity> indexed_;
    std::set<AssetIdentity> incomplete_;
};

} // namespace eld::asset
