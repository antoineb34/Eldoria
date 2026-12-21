#pragma once

#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <set>

#include "capture/SceneCapture.h"
#include "live/LiveService.h"
#include "live/LiveSocket.h"
#include "publication/PublicationPlan.h"

namespace eld::forge {
class WorldInspection;
class DefinitionSession;
class ModelSession;
}

namespace eld::forge {
struct ModelAnimationPreview;
}

namespace eld::forge::live {

class Workspace {
public:
    explicit Workspace(const LiveServiceOptions& options);
    ~Workspace();

    nlohmann::json status() const;
    // Use only under the workspace lock; a copy is a read-only project snapshot.
    cache::Cache projectCache() const { return cache(); }
    const std::vector<PublishedAsset>& publishedAssets() const { return assets_; }
    std::string localEditorSession();

    struct WorldRevision {
        std::string name;
        std::uint64_t revision;
        std::uint64_t previewRevision;
        bool shared;
    };

    std::optional<WorldRevision> worldRevision() const;
    nlohmann::json run(const nlohmann::json& request);
    // Caller serializes access with socket requests. Native commands are
    // journalled in the same format, but never decoded back into commands.
    nlohmann::json applyWorld(const std::string& session, const std::string& draft,
        std::uint64_t revision, const std::string& id, const CommandSequence& sequence);
    nlohmann::json applyDefinition(
        const std::string& session,
        const std::string& draft,
        std::uint64_t revision,
        const std::string& transaction,
        const CommandSequence& sequence);

    const WorldInspection& worldInspection(const std::string& draft) const;
    const DefinitionSession& definitionInspection(
        const std::string& draft) const;

    struct DefinitionRevision {
        std::string name;
        std::uint64_t revision;
        std::uint64_t previewRevision;
        bool shared;
        bool delivered;
        bool canUndo;
        bool canRedo;
    };
    std::optional<DefinitionRevision> definitionRevision(
        const std::string& draft) const;

    // Access only while the workspace lock is held.
    std::shared_ptr<const render::RenderModel> modelPreview(const std::string& draft);
    ModelAnimationPreview modelAnimationPreview(const std::string& draft, const NamedGeometry& clip);
    const ModelSession& modelInspection(const std::string& draft) const;
    std::optional<WorldRevision> modelRevision(const std::string& draft) const;

    nlohmann::json inspect(const nlohmann::json& request);
    std::pair<CaptureScene, CaptureRequest> prepareCapture(const nlohmann::json& request);
    void observeCapture(const nlohmann::json& request) const noexcept;
    std::optional<std::pair<graphics::RgbaImage, std::uint64_t>> imageCapture(const nlohmann::json& request);

private:
    struct Agent;
    struct Draft;
    struct Overlay;
    struct Record;

    using Json = nlohmann::json;
    using Clock = std::chrono::steady_clock;

    Json change(const std::string& agent, const Json& request, const CommandSequence* native = nullptr);
    Json dispatch(const Json& input, const CommandSequence* native);
    Json deliver(const std::string& name, Draft& draft, const Json& options);
    Json exportPlan() const;
    std::unique_ptr<Draft> makeDraft(const cache::Cache& cache, std::string owner, const Json& recipe,
        const std::vector<PublishedAsset>& assets, const std::vector<std::size_t>& transactions = {}) const;
    std::string authenticate(const Json& request);
    Draft& draft(const Json& request);
    const Draft& draft(const Json& request) const;
    void save(const Json& entry);
    void recover();
    const cache::Cache& cache() const;

    LiveServiceOptions options_;
    std::string sourceSnapshot_;
    cache::Cache source_;
    Descriptor journal_;
    std::unique_ptr<Overlay> overlay_;
    std::vector<PublishedAsset> assets_;
    Json steps_ = Json::array();
    std::map<std::string, Agent> agents_;
    std::map<std::string, std::unique_ptr<Draft>, std::less<>> drafts_;
    std::set<std::string,std::less<>> discardedDocuments_;
    std::map<std::pair<std::string, std::string>, Record> accepted_;
    std::optional<std::string> world_;
    std::uint64_t change_ = 0;
    bool journalFailed_ = false;
    bool recovering_ = false;
};

}
