#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "animation/FrameStore.h"
#include "command/CommandSequence.h"

namespace eld::forge {

using PublicationIdentity = std::variant<TextureTarget, SpriteTarget, StoredModel,
    assets::animation::CreatedFrameSet, DefinitionTarget, WorldTarget>;

struct PublishedAsset {
    std::string name;
    PublicationIdentity identity;
};

struct PublicationResult {
    std::string sourceSnapshot;
    std::string publishedSnapshot;
    std::vector<PublishedAsset> assets;
};

std::string writePublicationResult(const PublicationResult& result);

class PublicationPlan {
public:
    static PublicationPlan read(std::string_view json);
    static PublicationPlan load(const std::filesystem::path& file);

    // Exercise the full plan on a disposable candidate. Return its source fingerprint only.
    std::string validate(const cache::Cache& cache) const;
    PublicationResult publish(const cache::Cache& cache,
                              std::optional<std::string_view> expectedSource = std::nullopt) const;

private:
    explicit PublicationPlan(std::string document) : document_(std::move(document)) {}
    PublicationResult execute(const cache::Cache& cache, cache::StagedEditMode mode,
                              std::optional<std::string_view> expectedSource) const;

    std::string document_;
    std::filesystem::path directory_;
};

}
