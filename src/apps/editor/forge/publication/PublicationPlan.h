#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "animation/FrameStore.h"
#include "command/CommandSequence.h"
#include "graphics/model/ModelCompiler.h"

namespace eld::forge {

using PublicationIdentity = std::variant<TextureTarget, SpriteTarget, StoredModel,
    assets::animation::CreatedFrameSet, DefinitionTarget, WorldTarget>;

struct EmbeddedTextureReport {
    graphics::model::Id sourceId;
    assets::image::TextureId nativeId;
    std::size_t width;
    std::size_t height;
    std::size_t originalColours;
    std::size_t resultingColours;
    bool quantized;
    double maxColourError;
    double meanColourError;
    std::size_t transparencyChanges;
    std::vector<std::string> warnings;
};

struct ModelPublicationReport {
    graphics::ModelConversionReport geometry;
    std::vector<EmbeddedTextureReport> embeddedTextures;
};

struct PublishedAsset {
    std::string name;
    PublicationIdentity identity;
    std::optional<ModelPublicationReport> conversion;
};

struct PublicationResult {
    std::string sourceSnapshot;
    std::string publishedSnapshot;
    std::vector<PublishedAsset> assets;
};

std::string writePublicationResult(const PublicationResult& result, bool published = true);
nlohmann::json resolvePublicationRecipe(nlohmann::json recipe, const std::vector<PublishedAsset>& prior);

class PublicationPlan {
public:
    static constexpr std::size_t MaxBytes = 16 * 1024 * 1024;
    static constexpr std::size_t MaxStepsPerCommit = 128;

    // Version 1 is a single ordered group. Version 2 adds a contiguous,
    // one-based commit number to each step. Names remain unique across
    // the entire plan. All groups are staged in one atomic directory edit.
    static PublicationPlan read(std::string_view json);
    static PublicationPlan load(const std::filesystem::path& file);
    // Observation checkpoints carry their own recipes and never open import files.
    static PublicationPlan readSelfContained(std::string_view json);
    std::string_view document() const { return document_; }

    using Inspect = std::function<void(const cache::Cache&, const PublicationResult&)>;
    // Supply the independently verified candidate only for the duration of the call.
    PublicationResult inspect(const cache::Cache& cache, const Inspect& inspect,
                              std::optional<std::string_view> expectedSource = std::nullopt) const;

    // Exercise the full plan on a disposable candidate. Return its source fingerprint only.
    std::string validate(const cache::Cache& cache) const;
    PublicationResult publish(const cache::Cache& cache,
                              std::optional<std::string_view> expectedSource = std::nullopt,
                              std::optional<std::string_view> expectedCandidate = std::nullopt) const;

    // Apply one self-contained group on a disposable copy of the verified
    // project head. Previous identities remain available for symbolic links.
    PublicationResult appendCommit(const cache::Cache& copy, std::string_view expectedHead,
                                   const std::vector<PublishedAsset>& previous) const;

private:
    explicit PublicationPlan(std::string document) : document_(std::move(document)) {}
    PublicationResult execute(const cache::Cache& cache, cache::StagedEditMode mode,
                              std::optional<std::string_view> expectedSource,
                              std::optional<std::string_view> expectedCandidate, const Inspect& inspect,
                              const std::vector<PublishedAsset>& previous = {}) const;

    std::string document_;
    std::filesystem::path directory_;
};

}
