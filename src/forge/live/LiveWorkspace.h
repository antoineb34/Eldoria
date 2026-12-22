#pragma once
#include "live/GameplayAuthoring.h"

#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "capture/SceneCapture.h"
#include "graphics/appearance/NpcAppearanceBuilder.h"
#include "live/LiveService.h"
#include "live/LiveSocket.h"
#include "live/ProjectCommit.h"
#include "publication/PublicationPlan.h"

namespace eld::forge {
class WorldInspection;
class DefinitionSession;
class ModelSession;
class ImageSession;
namespace animation { class FrameSession; }
}

namespace eld::forge {
struct ModelAnimationPreview;
}

namespace eld::forge::live {

struct AnimationSource;

// Pin the backing files for as long as any reader needs the resolved view.
struct ProjectView {
    std::shared_ptr<const cache::Cache> cache;
    std::uint64_t revision = 0;
    std::vector<std::string> diagnostics;
    // Temporary model links have no native ID. Resolve them only in the working view.
    std::map<std::uint16_t,graphics::NpcModelOverrides> npcOverrides;
};

class Workspace {
public:
    explicit Workspace(const LiveServiceOptions& options);
    ~Workspace();

    nlohmann::json status() const;
    // Call under the workspace lock. Publication reads committed data only.
    // Authenticated embedded editor can attach a view without claiming ownership.
    std::optional<std::string> editorDocument(const CommandTarget& target) const;
    std::optional<std::string> sharedDocument(const CommandTarget& target) const;
    std::uint64_t projectRevision() const noexcept { return projectRevision_; }
    ProjectView projectView() const;
    // Keep the backing overlay alive when copying it outside the host lock.
    ProjectView committedProjectView() const;
    // The embedded editor and the originating author can pin an isolated scene.
    // The handle follows edits. A pinned copy never changes underneath a play tab.
    ProjectView previewView(std::uint64_t id, const std::string& agent);
    nlohmann::json previewList() const;
    cache::Cache projectCache() const { return cache(); }
    const std::vector<PublishedAsset>& publishedAssets() const { return assets_; }
    std::string localEditorSession();
    // Resolve socket identity under the host lock without journalling a UI action.
    std::string playtestAgent(const nlohmann::json& request);

    struct WorldRevision {
        std::string name;
        std::uint64_t revision;
        std::uint64_t previewRevision;
        bool shared;
    };

    // No-argument lookup preserves the legacy journal/CLI world. Region
    // lookup routes the editor and exports to their actual document.
    std::optional<WorldRevision> worldRevision() const;
    std::optional<WorldRevision> worldRevision(std::uint16_t region) const;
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

    struct AssetDocumentRevision {
        std::string name;
        std::uint64_t revision;
        std::uint64_t previewRevision;
        bool shared;
        bool delivered;
        bool canUndo;
        bool canRedo;
    };
    using DefinitionRevision = AssetDocumentRevision;
    std::optional<AssetDocumentRevision> documentRevision(const std::string& draft) const;
    // Conversion choices follow a sealed revision, even if its numeric ID is reused.
    nlohmann::json committedOptions(const std::string& draft) const;
    const ImageSession& imageInspection(const std::string& draft) const;
    const animation::FrameSession& frameInspection(const std::string& draft) const;
    std::optional<DefinitionRevision> definitionRevision(
        const std::string& draft) const;

    // Access only while the workspace lock is held.
    std::shared_ptr<const render::RenderModel> modelPreview(const std::string& draft);
    ModelAnimationPreview modelAnimationPreview(const std::string& draft, const NamedGeometry& clip);
    const ModelSession& modelInspection(const std::string& draft) const;
    // Detach editable geometry without requiring a native compilation.
    nlohmann::json modelCopyRecipe(const std::string& draft) const;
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

    void checkWorldClaims(const WorldTarget& target, const std::string& name, bool independent) const;
    void checkNpcAuthority(std::uint16_t id, const std::string& agent) const;
    std::string npcModelSnapshot(const ProjectView& view, std::uint16_t model) const;
    void checkNpcActivation(const Draft& item, const std::string& agent) const;
    void checkNpcLinks(const Draft& parent) const;
    Json prepareAsset(const std::string& agent, const Json& request, std::unique_ptr<Draft>& candidate);
    Json prepareOpen(const std::string& agent, const Json& request, std::unique_ptr<Draft>& candidate,
                     bool legacyOpen = false);
    void installAsset(const Json& result, std::unique_ptr<Draft> candidate);
    Json exportAsset(const Json& arguments) const;
    void checkAssetSource(const Json& arguments) const;
    Json openNpcModel(const std::string& agent, const Json& request);
    Json change(const std::string& agent, const Json& request, const CommandSequence* native = nullptr,
                const Json* replay = nullptr);
    Json dispatch(const Json& input, const CommandSequence* native);
    struct Candidate;
    std::unique_ptr<Candidate> stageCommit(const std::string& agent, const Json& request) const;
    void install(Candidate& candidate) noexcept;
    Json prepareRelease(const Json& request) const;
    std::unique_ptr<Draft> makeDraft(const cache::Cache& cache, std::string owner, const Json& recipe,
        const std::vector<PublishedAsset>& assets, const std::vector<std::size_t>& transactions = {}) const;
    std::string authenticate(const Json& request);
    Draft& draft(const Json& request);
    const Draft& draft(const Json& request) const;
    void restoreSealed(Draft& item) const;
    void noteChange(const std::string& agent, const Json& request, const Json& result);
    AnimationSource animationSource(const Draft& item, const Json& arguments) const;
    Json inspectProject(const Json& request, const std::string& agent);
    struct LinkedScene;
    LinkedScene& linkedScene(std::uint64_t id, const std::string& agent, std::string_view map = {});
    std::unique_ptr<LinkedScene> buildScene(std::uint64_t id, const std::string& agent,
                                            const Json& members, std::uint64_t revision) const;
    std::map<std::uint64_t, std::unique_ptr<LinkedScene>> previews_;
    void save(const Json& entry);
    void recover();
    const cache::Cache& cache() const;

    LiveServiceOptions options_;
    GameplayAuthoring gameplay_;
    std::string sourceSnapshot_;
    cache::Cache source_;
    Descriptor journal_;
    std::shared_ptr<Overlay> overlay_;
    std::uint64_t projectRevision_ = 0;
    mutable ProjectView workingView_;
    std::vector<PublishedAsset> assets_;
    ProjectHistory history_;
    std::map<std::string, Agent> agents_;
    std::string localEditor_;
    std::map<std::string, std::unique_ptr<Draft>, std::less<>> drafts_;
    std::set<std::string,std::less<>> discardedDocuments_;
    std::map<std::pair<std::string, std::string>, Record> accepted_;
    // Ephemeral requests carry no editing rights. Revalidate owner, revision
    // and generation when the operator approves one.
    std::map<std::string, Json> handoffRequests_;
    std::optional<std::string> world_;
    std::uint64_t change_ = 0;
    bool journalFailed_ = false;
    bool recovering_ = false;
};

}
