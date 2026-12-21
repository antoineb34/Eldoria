#pragma once

#include "explorer/CacheSelection.h"
#include <string_view>

namespace eld::elforge {

enum class DocumentPresentation { Native, ModelDraft, WorldRegion };

inline constexpr std::string_view ModelDraftPrefix="forge/shared-model/";

inline bool isModelDraft(const CacheSelection& selection) noexcept {
    return selection.key.starts_with(ModelDraftPrefix);
}

// The tab/document identity selects a presenter; no independent application
// mode can redirect an active document. Pending model creation has priority
// only until the Forge draft receives its document identity.
inline DocumentPresentation documentPresentation(const CacheSelection& selection,
                                                  bool modelRequestPending,
                                                  bool editRegion) noexcept {
    if (modelRequestPending || isModelDraft(selection))
        return DocumentPresentation::ModelDraft;
    if (editRegion && selection.type==CacheTreeNodeType::MapRegion)
        return DocumentPresentation::WorldRegion;
    return DocumentPresentation::Native;
}

} // namespace eld::elforge
