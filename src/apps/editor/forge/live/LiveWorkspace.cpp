#include "live/LiveWorkspace.h"
#include "live/AssetActions.h"
#include "live/ToolInspection.h"
#include "live/AnimationInspection.h"
#include "publication/CompileOptions.h"
#include "live/AssetExport.h"
#include "command/StagedInput.h"
#include "live/DocumentLifecycle.h"
#include "live/DocumentIdentity.h"
#include "live/DraftAuthority.h"
#include "live/WorkingAssets.h"
#include "live/ProjectInspection.h"
#include "inspection/BinaryInspection.h"
#include "live/NpcInspection.h"
#include "live/NpcModelLink.h"
#include "definition/npc/NpcStore.h"
#include "graphics/model/CompiledFace.h"
#include "live/ReleaseManifest.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cerrno>
#include <cmath>
#include <fstream>
#include <stdexcept>
#include <system_error>
#include <utility>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <openssl/rand.h>

#include "animation/FrameEncoder.h"
#include "animation/FrameSession.h"
#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "command/LiveDraftPolicy.h"
#include "definition/DefinitionSession.h"
#include "definition/DefinitionFields.h"
#include "diagnostics/Privacy.h"
#include "diagnostics/Telemetry.h"
#include "image/ImageSession.h"
#include "image/IndexedImageEncoder.h"
#include "cache/NativeLayout.h"
#include "inspection/CacheProfile.h"
#include "inspection/WorldInspection.h"
#include "inspection/SceneAudit.h"
#include "model/ModelSession.h"

namespace eld::forge::live {
namespace fs = std::filesystem;
namespace diag = diagnostics;
namespace {
using Json = nlohmann::json;

constexpr auto MaxJournal = 64 * 1024 * 1024;
constexpr auto MaxCommands = 4096;
constexpr auto MaxActiveDocuments = 128;

[[noreturn]] void error(ErrorKind kind, const std::string& message) {
    throw ForgeError(kind, message);
}

std::string_view category(ErrorKind kind) {
    using enum ErrorKind;
    switch (kind) {
    case Recipe: return "recipe";
    case Target: return "target";
    case Selection: return "selection";
    case Operation: return "operation";
    case Compilation: return "compilation";
    case Conflict: return "conflict";
    case Publication: return "publication";
    }
    return "operation";
}

std::string identifier(const Json& value) {
    auto name = value.get<std::string>();
    if (name.empty() || name.size() > 64 || !std::ranges::all_of(name, [](unsigned char ch) {
            return std::isalnum(ch) || ch == '_' || ch == '-' || ch == '.';
        })) {
        error(ErrorKind::Recipe, "Expected a name of 1–64 letters, numbers, dots, underscores or hyphens");
    }
    return name;
}

template<class T>
T number(const Json& value, T maximum) {
    if (!value.is_number_unsigned() || value.get<std::uint64_t>() > static_cast<std::uint64_t>(maximum)) {
        error(ErrorKind::Recipe, "Expected an unsigned integer within the supported range");
    }
    return value.get<T>();
}

// Placement identities may exceed the integer precision of a JSON client.
// Accept inspect's decimal strings as well as exact unsigned CLI arguments.
template<class Id>
std::optional<Id> worldFilter(const Json& arguments, const char* key) {
    if (!arguments.contains(key)) return {};
    const auto& value = arguments.at(key);
    if (!value.is_string()) return Id{number(value,UINT64_MAX)};
    const auto& digits = value.get_ref<const std::string&>();
    std::uint64_t id{};
    const auto end = digits.data() + digits.size();
    const auto [ptr, ec] = std::from_chars(digits.data(),end,id);
    if (ec != std::errc{} || ptr != end)
        error(ErrorKind::Recipe, "Expected an unsigned decimal world identity");
    return Id{id};
}

std::string token() {
    std::array<unsigned char, 24> bytes{};
    if (RAND_bytes(bytes.data(), bytes.size()) != 1) throw std::runtime_error("Cannot generate Forge session token");
    constexpr std::string_view hex = "0123456789abcdef";
    std::string value;
    for (const auto byte : bytes) {
        value += hex[byte >> 4];
        value += hex[byte & 15];
    }
    return value;
}

Descriptor openJournal(const fs::path& path) {
    requirePrivateDirectory(path);
    Descriptor file(::open((path / "journal.jsonl").c_str(), O_CREAT | O_RDWR | O_APPEND | O_CLOEXEC | O_NOFOLLOW, 0600));
    struct stat status{};
    if (file.get() < 0 || ::fstat(file.get(), &status) < 0) throw std::runtime_error("Cannot open live Forge journal");
    if (!S_ISREG(status.st_mode) || (status.st_mode & 077) != 0 || status.st_uid != ::geteuid() ||
        ::flock(file.get(), LOCK_EX | LOCK_NB) != 0) {
        throw std::runtime_error("Forge journal must be private and have only one active service");
    }
    return file;
}

void syncDirectory(const fs::path& path) {
    const Descriptor directory(::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    if (directory.get() < 0 || ::fsync(directory.get()) != 0) {
        throw std::runtime_error("Cannot sync Forge session directory");
    }
}

void discardAbandonedPreviews(const fs::path& state) {
    for (const auto& entry : fs::directory_iterator(state)) {
        const auto name = entry.path().filename().string();
        if (name.starts_with("preview-") && name.size() == 14 && fs::is_directory(entry.symlink_status()) &&
            fs::is_regular_file(fs::symlink_status(entry.path() / ".forge-live-preview"))) {
            // An immutable view may still be pinned across a service restart.
            Descriptor marker(::open((entry.path() / ".forge-live-preview").c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW));
            if (marker.get() >= 0 && ::flock(marker.get(), LOCK_EX | LOCK_NB) == 0)
                fs::remove_all(entry.path());
        }
    }
}

Json recipe(const Json& target, Json commands = Json::array()) {
    return {{"format", "eldoria.forge"}, {"version", 1}, {"target", target}, {"commands", std::move(commands)}};
}

Json plan(Json steps) {
    return {{"format", "eldoria.forge.publication"}, {"version", 1}, {"steps", std::move(steps)}};
}

void requireSelfContained(const Json& value) {
    (void)PublicationPlan::readSelfContained(plan(Json::array({{{"name","draft"},{"recipe",value}}})).dump());
}

CommandSequence parseRecipe(const Json& value, const std::vector<PublishedAsset>& assets) {
    auto resolved = diag::measure(diag::Stage::References, [&] { return resolvePublicationRecipe(value, assets).dump(); });
    return CommandReader{}.read(resolved);
}

CommandSequence parseBatch(const CommandTarget& target, const Json& subject, Json commands,
                           const std::vector<PublishedAsset>& assets) {
    // The bound target was validated when the document opened. Resolve new
    // references without serializing and decoding its full input per stroke.
    if (!subject.contains("input") && !subject.contains("source_native"))
        return parseRecipe(recipe(subject,std::move(commands)),assets);
    Json context{{"type",subject.at("type")}};
    auto resolved = resolvePublicationRecipe(recipe(context,std::move(commands)),assets);
    return CommandReader{}.readCommands(target,resolved.at("commands"));
}

void copyNativeCache(const cache::Cache& source, const fs::path& destination) {
    fs::create_directory(destination);
    const auto root = source.list().front().path.parent_path();
    cache::NativeLayout::copyFiles(root,destination);
    std::ofstream marker(destination / ".asset-pipeline-copy");
    if (!(marker << "Disposable Forge preview cache\n")) throw std::runtime_error("Cannot mark preview cache");
}

Json validation(const Validation& result) {
    auto issues = Json::array();
    for (const auto& issue : result.errors) {
        issues.push_back({{"category", category(issue.kind)}, {"message", issue.message}});
    }
    return {{"valid", result.valid()}, {"errors", std::move(issues)}};
}

world::TerrainLayerPosition tilePosition(const Json& value) {
    return {number(value.at("x"), 16383), number(value.at("y"), 16383), number(value.at("plane"), 3)};
}

// A group can be removed through just one selected member. Protect the
// regions of every member on both sides of the edit, including during undo.
std::set<PlacementId> changedGroupMembers(const PlacementGroups& before, const PlacementGroups& after) {
    std::set<PlacementId> members;
    const auto collect = [&](const PlacementGroups& groups, const PlacementGroups& other) {
        for (const auto& [id,group] : groups) {
            const auto found = other.find(id);
            if (found == other.end() || found->second != group)
                members.insert(group.members.begin(),group.members.end());
        }
    };
    collect(before,after);
    collect(after,before);
    return members;
}

std::set<std::uint16_t> affectedRegions(const WorldSession& before, const WorldSession& after,
                                        bool includePlacementState) {
    std::set<std::uint16_t> affected;
    const auto members = includePlacementState
        ? changedGroupMembers(before.groups(),after.groups()) : std::set<PlacementId>{};
    const bool checkPlacements = includePlacementState &&
        (!members.empty() || before.identities() != after.identities());
    for (const auto id : before.target().regions) {
        const bool present = bool(before.terrainSnapshot(id));
        if (present != bool(after.terrainSnapshot(id)) ||
            (present && before.sourceRegion(id) != after.sourceRegion(id))) {
            affected.insert(id);
            continue;
        }
        if (!present || !checkPlacements) continue;
        // Replacing a placement with an identical spawn still invalidates
        // existing references to its ID. Compare effective IDs, including the
        // implicit IDs of untouched cache records.
        const auto count = before.spawns(id).size();
        for (std::size_t i = 0; i < count; ++i) {
            const auto previous = before.placementAt(id,i)->id;
            if (previous != after.placementAt(id,i)->id || members.contains(previous)) {
                affected.insert(id);
                break;
            }
        }
    }
    return affected;
}

}

struct Workspace::Agent {
    std::string token;
    std::optional<Clock::time_point> seen;
    std::optional<std::string> activeDraft;
    mutable bool diagnosedConnected = false;
    std::uint64_t lastChange = 0;
    Json lastHandoff = nullptr;
};

struct Workspace::Record {
    Json request;
    Json result;
};

struct Workspace::Overlay {
    fs::path root;
    Descriptor lease;
    cache::Cache cache;

    Overlay(const fs::path& state, const cache::Cache& source)
        : root(create(state)), lease(::open((root / ".forge-live-preview").c_str(),
              O_CREAT | O_RDWR | O_CLOEXEC | O_EXCL, 0600)), cache(copy(source)) {}
    ~Overlay() { std::error_code ignored; fs::remove_all(root, ignored); }

private:
    static fs::path create(const fs::path& state) {
        auto path = (state / "preview-XXXXXX").string();
        if (!::mkdtemp(path.data())) throw std::runtime_error("Cannot create disposable Forge preview");
        return path;
    }

    cache::Cache copy(const cache::Cache& source) {
        try {
            if (lease.get() < 0 || ::flock(lease.get(), LOCK_SH | LOCK_NB) != 0)
                throw std::runtime_error("Cannot pin preview directory");
            copyNativeCache(source, root / "cache");
            return cache::Cache(root / "cache");
        } catch (...) {
            std::error_code ignored;
            fs::remove_all(root, ignored);
            throw;
        }
    }
};

struct Workspace::Draft {
    DraftAuthority authority;
    std::optional<NpcModelLink> npcLink;
    std::string documentId;
    // A sealed recipe can be inspected again without keeping its full session hot.
    ProjectSteps prior;
    Json sealedRecipe;
    Json sealedOptions = Json::object();
    std::optional<assets::animation::CreatedFrameSet> assignedFrames;
    std::unique_ptr<Overlay> historicalBase;
    std::shared_ptr<const cache::Cache> captureCache;
    std::unique_ptr<WorldInspection> resolvedWorld;
    bool captureNeedsRefresh = false;
    Json journal;
    CommandTarget target;
    std::variant<std::monostate, std::unique_ptr<ImageSession>, std::unique_ptr<ModelSession>,
        std::unique_ptr<animation::FrameSession>, std::unique_ptr<DefinitionSession>, std::unique_ptr<WorldInspection>> session;
    std::unique_ptr<WorldCapture> capture;
    std::uint64_t revision = 0;
    std::uint64_t previewRevision = 0;
    bool delivered = false;
    bool shared = false;
    bool independentWorld = false;
    Json focus = nullptr;
    std::vector<std::size_t> transactions;
    std::size_t historyCursor = 0;
    std::vector<std::string> transactionAuthors;
    std::string historyPolicy = "personal";

    // Editor working copies are journaled for crash recovery, but are not
    // logically saved until an explicit document checkpoint. Only an explicit
    // commit adds a recipe to the release plan, including for legacy drafts.
    struct Checkpoint {
        Json recipe;
        std::vector<std::size_t> transactions;
        std::vector<std::string> authors;
    };
    DocumentLifecycle documentLifecycle;
    std::optional<Checkpoint> documentCheckpoint;

    bool assetDocument() const {
        return std::holds_alternative<WorldTarget>(target) ? independentWorld : liveDraftPolicy(target).document;
    }

    void inheritDocumentState(const Draft& previous) {
        authority = previous.authority;
        npcLink = previous.npcLink;
        documentId = previous.documentId;
        independentWorld = previous.independentWorld;
        documentLifecycle=previous.documentLifecycle;
        documentCheckpoint=previous.documentCheckpoint;
    }

    void markDocumentEdit(const std::string& agent) {
        documentLifecycle.edited(agent==authority.owner);
    }

    void checkpointDocument() {
        const Checkpoint next{activeRecipe(),
            std::vector<std::size_t>(transactions.begin(),transactions.begin()+historyCursor),
            std::vector<std::string>(transactionAuthors.begin(),transactionAuthors.begin()+historyCursor)};
        documentCheckpoint=next;
        documentLifecycle.saved();
    }

    template<class T>
    T& get() { return *std::get<std::unique_ptr<T>>(session); }
    template<class T>
    const T& get() const { return *std::get<std::unique_ptr<T>>(session); }

    std::set<std::uint16_t> execute(const CommandSequence& sequence) {
        if (std::holds_alternative<WorldTarget>(target)) return get<WorldInspection>().execute(sequence);
        std::visit([&](auto& item) {
            using T = std::decay_t<decltype(item)>;
            if constexpr (!std::is_same_v<T, std::monostate> && !std::is_same_v<T, std::unique_ptr<WorldInspection>>) {
                CommandExecutor{}.execute(*item, sequence);
            }
        }, session);
        return {};
    }

    std::size_t activeCommandCount() const {
        std::size_t count = 0;
        for (std::size_t i = 0; i < historyCursor; ++i)
            count += transactions.at(i);
        return count;
    }

    Json activeRecipe() const {
        auto result = journal;
        auto& commands = result.at("commands");
        const auto count = activeCommandCount();
        while (commands.size() > count)
            commands.erase(commands.size() - 1);
        return result;
    }

    Json summary() const {
        // Keep status polling independent of the size of embedded inputs.
        auto targetSummary = Json::object();
        for (const auto& [key,value] : journal.at("target").items()) {
            if (key == "source_native") continue;
            if (key != "input") targetSummary[key] = value;
            else for (const auto& [field,metadata] : value.items())
                if (field != "data") targetSummary[key][field] = metadata;
        }
        Json result{{"owner",authority.owner}, {"generation",authority.generation}, {"document_id",documentId},
                {"target",std::move(targetSummary)}, {"revision",revision},
                {"preview_revision", previewRevision}, {"delivered", delivered}, {"shared", shared},
                {"history_policy", historyPolicy},
                {"reservations_enabled", authority.reservationsEnabled},
                {"reservations", authority.reservations},
                {"history_cursor", historyCursor},
                {"document_managed", documentLifecycle.managed}, {"document_dirty", documentLifecycle.dirty && !delivered},
                {"document_saved", documentCheckpoint.has_value()}, {"document_collaborator_edited", documentLifecycle.collaboratorEdited},
                {"transaction_authors", transactionAuthors},
                {"can_undo", historyCursor > 0},
                {"can_redo", historyCursor < transactions.size()},
                {"working_area", focus}};
        if (independentWorld) result["independent_world"] = true;
        if (npcLink) result["npc_link"] = npcLink->describe(!delivered && historyCursor != 0);
        return result;
    }
};

// A candidate owns every changed object. No live draft, cache or history is
// replaced until validation, dependency reload and the journal fsync succeed.
struct Workspace::Candidate {
    ProjectHistory history;
    std::shared_ptr<Overlay> overlay;
    std::vector<PublishedAsset> assets;
    std::map<std::string,std::unique_ptr<Draft>,std::less<>> replacements;
    Json receipt;
};

std::unique_ptr<Workspace::Candidate> Workspace::stageCommit(
    const std::string& agent, const Json& request) const {
    const auto& op = request.at("op");
    if ((op != "deliver" || request.contains("commit_revision")) &&
        number(request.at("commit_revision"), UINT64_MAX) != history_.entries.size())
        error(ErrorKind::Conflict, "Committed project revision changed");

    auto next = std::make_unique<Candidate>();
    auto& history = next->history;
    history = history_;
    const auto first = history.steps.size();
    const auto revision = history.entries.size() + 1;
    std::map<std::string,std::size_t> selected;
    std::set<std::string> withdrawn;
    std::set<std::uint16_t> withdrawnRegions;
    if (op == "compensate") {
        // A map may have been closed after committing, and reopened under a
        // different name. Guard its native regions rather than assuming the
        // original document is still resident.
        if (!history.active.empty()) {
            const auto first = history.latest().at("first_step").get<std::size_t>();
            for (std::size_t i = first; i < history.steps.size(); ++i) {
                const auto& target = history.steps[i]->at("recipe").at("target");
                if (target.at("type") == "world")
                    for (const auto& region : target.at("regions"))
                        withdrawnRegions.insert(region.get<std::uint16_t>());
            }
        }
        history.compensate(agent);
        for (const auto& name : history.entries.back().at("drafts")) {
            const auto found = drafts_.find(name.get<std::string>());
            if (found == drafts_.end()) continue;
            const auto& draft = *found->second;
            withdrawn.insert(draft.documentId);
            if (draft.npcLink)
                withdrawn.insert(documentIdentity(NativeProfile,sourceSnapshot_,draft.npcLink->target(),{}));
        }
    } else {
        auto names = Json::array();
        auto members = op == "deliver" ? Json::array({
            {{"draft",request.at("draft")},{"revision",request.at("revision")},
             {"options",request.value("options",Json::object())}}
        }) : request.at("members");
        // Expand symbolic links before sorting. A linked draft and the exact
        // occurrence it replaces always publish in the same candidate.
        std::map<std::uint16_t,NpcLinks> groups;
        for (const auto& member : members) {
            const auto name = identifier(member.at("draft"));
            const auto found = drafts_.find(name);
            if (found == drafts_.end() || !found->second->npcLink) continue;
            const auto& item = *found->second;
            if (!item.historyCursor)
                error(ErrorKind::Conflict,"Edit the private model before committing its NPC link");
            const auto& link = *item.npcLink;
            checkNpcAuthority(link.npc,agent);
            groups[link.npc].emplace(name,link);
        }
        std::vector<Json> updates;
        for (const auto& [id,links] : groups) {
            const auto target = links.begin()->second.target();
            const auto parent = editorDocument(target);
            if (parent) {
                auto member = std::ranges::find_if(members,[&](const Json& m){ return m.at("draft") == *parent; });
                const auto& npc = *drafts_.at(*parent);
                if (member != members.end()) {
                    if (member->contains("commands"))
                        error(ErrorKind::Conflict,"Apply NPC field changes before committing linked models");
                    const auto& value = std::get<eld::npc::NpcDefinition>(npc.get<DefinitionSession>().draft());
                    (*member)["commands"] = Json::array({linkNpcModels(value,links)});
                    continue;
                }
                if (!npc.transactions.empty())
                    error(ErrorKind::Conflict,"Include the pending NPC draft " + *parent + " in the commit");
                withdrawn.insert(npc.documentId);
            }
            const auto command = linkNpcModels(*npc::NpcStore(cache()).read(id),links);
            updates.push_back({{"commit",history.active.size()+1},
                {"name","npc-" + std::to_string(id) + "@link-" + std::to_string(revision)},
                {"recipe",recipe({{"type","definition"},{"family","npc"},{"id",id}},Json::array({command}))}});
        }
        for (const auto& member : orderMembers(members)) {
            const auto name = identifier(member.at("draft"));
            const auto found = drafts_.find(name);
            if (found == drafts_.end()) error(ErrorKind::Target,"Unknown Forge draft " + name);
            const auto& item = *found->second;
            // Validation runs under the workspace lock on the worker that
            // executes the request, including previously queued deliveries.
            item.authority.checkGeneration(op == "deliver" ? request : member,agent == localEditor_);
            if (!recovering_) item.authority.requireWholeDraft(agent);
            if (item.authority.owner != agent || item.delivered)
                error(ErrorKind::Conflict,"Commit requires an active draft owned by the caller: " + name);
            if (number(member.at("revision"),UINT64_MAX) != item.revision)
                error(ErrorKind::Conflict,"Forge draft revision changed: " + name);
            auto input = item.activeRecipe();
            auto& commands = input.at("commands");
            if (member.contains("commands")) {
                for (const auto& command : member.at("commands")) commands.push_back(command);
            }
            if (commands.size() > MaxCommands) error(ErrorKind::Recipe,"Commit command limit exceeded");
            auto stepName = name;
            if (std::holds_alternative<WorldTarget>(item.target)) {
                if (commands.empty()) error(ErrorKind::Conflict,"No pending world edits to commit");
                // A world stays open. Its immutable snapshots need distinct plan names.
                stepName += "@" + std::to_string(revision);
            }
            selected.emplace(name,history.steps.size());
            names.push_back(name);
            history.steps.push_back(std::make_shared<const Json>(Json{
                {"commit",history.active.size()+1}, {"name",stepName}, {"recipe",std::move(input)},
                {"options",member.value("options",Json::object())}}));
        }
        for (auto& step : updates) history.steps.push_back(std::make_shared<const Json>(std::move(step)));
        history.append(agent,names,first);
    }
    const auto start = Clock::now();
    PublicationResult result{sourceSnapshot_,sourceSnapshot_,{}};
    if (history.planBytes > PublicationPlan::MaxBytes)
        error(ErrorKind::Recipe, "The committed plan would exceed 16 MiB. Review publication.bytes before adding more content.");
    const bool incremental = op != "compensate" && first != 0;
    // A delta never writes to a pinned head. Copy the six native files only.
    // appendCommit also fingerprints that copy inside the staging transaction.
    if ((incremental || history.steps.empty()) && cacheFingerprint(options_.cache) != sourceSnapshot_)
        error(ErrorKind::Conflict,"Native source changed since the workspace opened");
    if (!history.steps.empty()) {
        next->overlay = diag::measure(diag::Stage::CacheCopy,[&] {
            return std::make_shared<Overlay>(options_.state, incremental ? cache() : source_);
        });
    }
    const auto copied = Clock::now();
    if (incremental) {
        result = PublicationPlan::readSelfContained(history.lastGroup().dump())
            .appendCommit(next->overlay->cache, history_.snapshot, assets_);
        // Journal receipts always identify the original source, even for deltas.
        result.sourceSnapshot = sourceSnapshot_;
    } else if (next->overlay) {
        result = PublicationPlan::readSelfContained(committedPlan(history.steps).dump())
            .publish(next->overlay->cache,sourceSnapshot_);
    }
    const auto verified = Clock::now();
    if (op == "compensate" && !history.active.empty() &&
        history.latest().at("candidate_snapshot") != result.publishedSnapshot)
        error(ErrorKind::Conflict,"Restored project differs from the previous committed snapshot");
    if (next->overlay) {
        const auto root = next->overlay->cache.list().front().path.parent_path();
        std::ofstream marker(root / ".eldoria-immutable-base");
        if (!(marker << "Read-only committed Forge snapshot\n"))
            error(ErrorKind::Publication,"Cannot protect the committed cache");
    }
    history.snapshot = result.publishedSnapshot;
    history.entries.back()["candidate_snapshot"] = history.snapshot;
    auto& output = next->receipt;
    output = Json::parse(writePublicationResult(result,false));
    output["copy_us"] = std::chrono::duration_cast<std::chrono::microseconds>(copied-start).count();
    output["publication_plan_us"] = std::chrono::duration_cast<std::chrono::microseconds>(verified-copied).count();
    output["staged_steps"] = incremental ? history.steps.size() - first : history.steps.size();
    output["incremental"] = incremental;
    output["commit_revision"] = revision;
    output["revision"] = revision;
    output["members"] = Json::array();
    next->assets = std::move(result.assets);
    // A preview only needs the compiled candidate. Never rebase, seal or
    // reload a draft, invalidate a release, install a candidate or persist a write.
    if (op == "preview_set") {
        auto& list = output["assets"].get_ref<Json::array_t&>();
        list.erase(list.begin(), list.begin()+first);
        return next;
    }
    const auto& base = next->overlay ? next->overlay->cache : source_;
    const diag::Scope reload(diag::Stage::DependencyReload);
    for (const auto& [name, previous] : drafts_) {
        if (previous->delivered) continue;
        const auto found = selected.find(name);
        const bool committing = found != selected.end();
        if (!committing && previous->npcLink && previous->historyCursor)
            previous->npcLink->check(*npc::NpcStore(base).read(previous->npcLink->npc));
        const auto* world = std::get_if<WorldTarget>(&previous->target);
        const bool rebase = withdrawn.contains(previous->documentId) ||
            (world && std::ranges::any_of(world->regions,[&](auto region){return withdrawnRegions.contains(region);}));
        if (rebase && !previous->transactions.empty())
            error(ErrorKind::Conflict,"Resolve pending edits on " + name + " before compensating its base");
        const bool seal = committing && !std::holds_alternative<WorldTarget>(previous->target);
        std::unique_ptr<Draft> current;
        if (seal) {
            // Retain the precise dependency prefix with the sealed recipe. It
            // must still replay if this group is compensated or an ID is reused.
            current = std::make_unique<Draft>();
            current->authority.owner = previous->authority.owner;
            current->target = previous->target;
            current->delivered = true;
            const auto index = found->second;
            current->prior.assign(history.steps.begin(),history.steps.begin()+index);
            current->journal = history.steps.at(index)->at("recipe");
            current->sealedOptions = history.steps.at(index)->at("options");
            // Allocation belongs to publication. Inspecting a historical
            // document can only replay its encoding choices.
            current->sealedOptions.erase("allocate_embedded_textures");
            current->sealedOptions.erase("embedded_image_options");
            current->transactions.assign(previous->transactions.begin(),
                previous->transactions.begin()+previous->historyCursor);
            current->transactionAuthors.assign(previous->transactionAuthors.begin(),
                previous->transactionAuthors.begin()+previous->historyCursor);
            const auto appended = current->journal.at("commands").size()-previous->activeCommandCount();
            if (appended) {
                current->transactions.push_back(appended);
                current->transactionAuthors.push_back(agent);
            }
            current->historyCursor = current->transactions.size();
            current->inheritDocumentState(*previous);
            const auto& published = next->assets.at(index);
            if (published.name != name) error(ErrorKind::Publication,"Incorrect committed asset identity");
            if (const auto* frames = std::get_if<assets::animation::CreatedFrameSet>(&published.identity))
                current->assignedFrames = *frames;
            const auto assigned = std::visit([](const auto& value) -> CommandTarget {
                using T = std::decay_t<decltype(value)>;
                if constexpr (std::is_same_v<T, assets::animation::CreatedFrameSet>)
                    return animation::FrameTarget{value.fileId};
                else return CommandTarget{value};
            },published.identity);
            current->documentId = documentIdentity(NativeProfile,sourceSnapshot_,assigned,name);
        } else if (committing) {
            // The committed terrain is the next edit's baseline. Replaying
            // relative terrain commands here would apply them twice.
            current = makeDraft(base,agent,recipe(previous->journal.at("target")),next->assets);
            current->documentId = previous->documentId;
            current->independentWorld = previous->independentWorld;
            if (current->independentWorld) current->checkpointDocument();
        } else {
            const std::vector<std::size_t> active(previous->transactions.begin(),
                previous->transactions.begin()+previous->historyCursor);
            current = makeDraft(base,previous->authority.owner,previous->activeRecipe(),next->assets,active);
            current->journal = previous->journal;
            current->transactions = previous->transactions;
            current->historyCursor = previous->historyCursor;
            current->transactionAuthors = previous->transactionAuthors;
            current->inheritDocumentState(*previous);
        }
        current->historyPolicy = previous->historyPolicy;
        current->authority = previous->authority;
        current->shared = previous->shared;
        current->revision = previous->revision + (committing || rebase ? 1 : 0);
        current->previewRevision = previous->previewRevision + 1;
        current->focus = previous->focus;
        if (committing) {
            output["members"].push_back({{"draft",name},{"revision",current->revision},
                {"document_id",current->documentId},{"delivered",seal}});
            if (op == "deliver") {
                output["document_id"] = current->documentId;
                output["revision"] = current->revision;
            }
        }
        next->replacements.emplace(name,std::move(current));
    }
    diag::Operation::count("reloaded_drafts",next->replacements.size());
    output["reload_us"] = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-verified).count();
    return next;
}

struct Workspace::LinkedScene {
    std::uint64_t id;
    std::string owner;
    Json members;
    Json receipt;
    ProjectView view;
    std::map<std::string,std::unique_ptr<WorldInspection>,std::less<>> worlds;
    std::map<std::string,std::unique_ptr<WorldCapture>,std::less<>> captures;
    bool dirty = false;
};

std::unique_ptr<Workspace::LinkedScene> Workspace::buildScene(
    std::uint64_t id, const std::string& agent, const Json& members, std::uint64_t revision) const {
    // Keep the preview set explicit. Other pending maps and partially encodable
    // models must not silently leak into the staged copy or block this scene.
    const Json job{{"op","preview_set"},{"members",members},{"commit_revision",revision}};
    auto candidate = stageCommit(agent,job);
    auto scene = std::make_unique<LinkedScene>();
    scene->id = id;
    scene->owner = agent;
    scene->members = members;
    scene->view.cache = std::shared_ptr<const cache::Cache>(candidate->overlay,&candidate->overlay->cache);
    scene->view.revision = projectRevision_;
    auto maps = Json::array();
    for (auto& member : scene->members) {
        const auto name = member.at("draft").get<std::string>();
        const auto& doc = *drafts_.at(name);
        member["generation"] = doc.authority.generation;
        if (!std::holds_alternative<WorldTarget>(doc.target)) continue;
        auto world = std::make_unique<WorldInspection>(*scene->view.cache,CommandSequence{doc.target,{}});
        scene->captures[name] = std::make_unique<WorldCapture>(*scene->view.cache,*world);
        scene->worlds[name] = std::move(world);
        maps.push_back(name);
    }
    auto& receipt = candidate->receipt;
    scene->receipt = {{"ok",true},{"preview_id",id},{"owner",agent},{"maps",maps},
        {"commit_revision",revision},{"project_revision",projectRevision_},{"committed",false},
        {"members",describeMembers(scene->members)},{"base_snapshot",history_.snapshot},
        {"candidate_snapshot",receipt.at("candidate_snapshot")},{"assets",std::move(receipt.at("assets"))},
        {"copy_us",receipt.at("copy_us")},{"publication_plan_us",receipt.at("publication_plan_us")}};
    return scene;
}

Json Workspace::previewList() const {
    auto list = Json::array();
    for (const auto& [id, scene] : previews_)
        list.push_back({{"preview_id",id},{"owner",scene->owner},{"dirty",scene->dirty},
            {"maps",scene->receipt.at("maps")},{"members",scene->members.size()}});
    return list;
}

Workspace::LinkedScene& Workspace::linkedScene(std::uint64_t id, const std::string& agent, std::string_view map) {
    if (journalFailed_) error(ErrorKind::Conflict,"Restart Forge before opening a preview");
    const auto it = previews_.find(id);
    if (it == previews_.end()) error(ErrorKind::Conflict,"Preview expired. Stage the current members again.");
    auto& scene = it->second;
    if (scene->owner != agent && (agent.empty() || agent != localEditor_))
        error(ErrorKind::Conflict,"Preview belongs to another author");
    if (!map.empty() && !scene->worlds.contains(map))
        error(ErrorKind::Target,"This map is outside the selected preview set");
    if (scene->dirty) {
        auto members = scene->members;
        for (auto& member : members) {
            const auto name = member.at("draft").get<std::string>();
            member["revision"] = drafts_.at(name)->revision;
        }
        // Never serve the prior rendering on a failed refresh. Only the
        // ephemeral selection follows edits. Actual commits still check revisions.
        scene = buildScene(id,scene->owner,members,history_.entries.size());
    }
    return *scene;
}

ProjectView Workspace::previewView(std::uint64_t id, const std::string& agent) {
    return linkedScene(id,agent).view;
}

void Workspace::install(Candidate& candidate) noexcept {
    previews_.clear();
    for (auto& [name, replacement] : candidate.replacements) drafts_.at(name).swap(replacement);
    assets_.swap(candidate.assets);
    overlay_.swap(candidate.overlay);
    std::swap(history_,candidate.history);
}

Json Workspace::prepareRelease(const Json& request) const {
    if (number(request.at("commit_revision"),UINT64_MAX) != history_.entries.size())
        error(ErrorKind::Conflict,"Committed project revision changed");
    if (history_.steps.empty()) error(ErrorKind::Conflict,"There is no committed content to release");
    if (cacheFingerprint(options_.cache) != sourceSnapshot_ ||
        cacheFingerprint(cache().list().front().path.parent_path()) != history_.snapshot)
        error(ErrorKind::Conflict,"The source or committed candidate changed");
    Json review{{"format","eldoria.forge.release"},{"version",1},
        {"commit_revision",history_.entries.size()},{"source_snapshot",sourceSnapshot_},
        {"candidate_snapshot",history_.snapshot},{"plan",committedPlan(history_.steps)}};
    // The release must be reproducible from the original source without a
    // live overlay. Independently cold-verify every group before issuing it.
    Overlay baseline(options_.state, source_);
    const auto replay = PublicationPlan::readSelfContained(review.at("plan").dump())
        .inspect(baseline.cache, {}, sourceSnapshot_);
    if (writePublicationResult(replay, false) !=
        writePublicationResult({sourceSnapshot_, history_.snapshot, assets_}, false))
        error(ErrorKind::Conflict,"Full release replay differs from the committed project");
    const auto path = writeRelease(options_.project,options_.cache,review);
    review.erase("plan");
    review["manifest"] = path.string();
    return review;
}


Workspace::Workspace(const LiveServiceOptions& options)
    : options_(options), sourceSnapshot_(cacheFingerprint(options.cache)), source_(options.cache),
      journal_(openJournal(options.state)) {
    (void)identifier(options.worldBuilder);
    discardAbandonedPreviews(options_.state);
    recovering_ = true;
    recover();
    recovering_ = false;
}

Workspace::~Workspace() = default;

const cache::Cache& Workspace::cache() const { return overlay_ ? overlay_->cache : source_; }

std::optional<std::string> Workspace::sharedDocument(const CommandTarget& target) const {
    const auto name = editorDocument(target);
    return name && drafts_.at(*name)->shared ? name : std::nullopt;
}

std::optional<std::string> Workspace::editorDocument(const CommandTarget& target) const {
    if (const auto* world = std::get_if<WorldTarget>(&target)) {
        std::optional<std::string> name;
        for (const auto region : world->regions) {
            const auto revision = worldRevision(region);
            if (!revision || (name && *name != revision->name)) return std::nullopt;
            name = revision->name;
        }
        return name;
    }
    if (!nativeDocumentKey(target)) return std::nullopt;
    const auto id = documentIdentity(NativeProfile, sourceSnapshot_, target, {});
    std::optional<std::string> found;
    for (const auto& [name, item] : drafts_) {
        if (item->delivered || item->documentId != id) continue;
        if (found) error(ErrorKind::Conflict, "Multiple legacy drafts exist for this native asset");
        found = name;
    }
    return found;
}

void Workspace::restoreSealed(Draft& item) const {
    if (!item.delivered || !std::holds_alternative<std::monostate>(item.session)) return;
    // Replay against the exact base for this step, never against its own output.
    std::unique_ptr<Overlay> prior;
    std::vector<PublishedAsset> dependencies;
    if (!item.prior.empty()) {
        prior = std::make_unique<Overlay>(options_.state, source_);
        dependencies = PublicationPlan::readSelfContained(committedPlan(item.prior).dump())
            .publish(prior->cache,sourceSnapshot_).assets;
    }
    const std::vector<std::size_t> active(item.transactions.begin(), item.transactions.begin() + item.historyCursor);
    auto replay = makeDraft(prior ? prior->cache : source_, item.authority.owner, item.activeRecipe(), dependencies, active);
    if (item.assignedFrames) {
        // Keep provisional IDs in the recipe. Inspection, playback and native export
        // use the actual published IDs, including after a later compensation.
        auto& session = replay->get<animation::FrameSession>();
        auto native = session.draft();
        const auto& ids = item.assignedFrames->frameIds;
        if (native.frames.size() != ids.size())
            error(ErrorKind::Publication,"Sealed frame count differs from the publication receipt");
        for (std::size_t i = 0; i < ids.size(); ++i) native.frames[i].id = ids[i];
        session.edit(std::move(native));
    }
    item.sealedRecipe = resolvePublicationRecipe(item.activeRecipe(),dependencies);
    item.historicalBase = std::move(prior);
    item.session = std::move(replay->session);
}

void Workspace::noteChange(const std::string& agent, const Json& request, const Json& result) {
    agents_.at(agent).lastChange = change_ + 1;
    if (request.at("op") == "gameplay") { ++change_; return; }
    if (isProjectCommit(request.at("op"))) {
        ++projectRevision_;
        ++change_;
        workingView_ = {};
        if (request.at("op") == "deliver") agents_.at(agent).activeDraft = request.at("draft").get<std::string>();
        return;
    }
    const auto name = result.value("draft", request.at("draft").get<std::string>());
    const auto removed = result.value("removed", false);
    std::erase_if(previews_, [&](const auto& entry) {
        auto& scene = *entry.second;
        for (const auto& member : scene.members) {
            if (member.at("draft") != name) continue;
            if (removed || result.contains("handoff") || !drafts_.contains(name)) return true;
            const auto& doc = *drafts_.at(name);
            if (doc.authority.owner != scene.owner || doc.authority.generation != member.at("generation")) return true;
            scene.dirty = true;
        }
        return false;
    });
    if (removed) {
        for (auto& [_, participant] : agents_)
            if (participant.activeDraft == name) participant.activeDraft.reset();
    } else if (!result.contains("handoff")) {
        agents_.at(agent).activeDraft = name;
    }
    ++change_;
    if (result.contains("handoff")) {
        auto notice = result.at("handoff");
        notice["change"] = change_;
        const auto to = notice.at("new_owner").get<std::string>();
        const auto from = notice.at("previous_owner").get<std::string>();
        auto& previous = agents_.at(from);
        if (!notice.contains("region") && previous.activeDraft == name) previous.activeDraft.reset();
        previous.lastHandoff = std::move(notice);
        // Delegation must not interrupt unrelated work in either participant's view.
        auto& recipient = agents_.at(to);
        if (to == agent || !recipient.activeDraft || recipient.activeDraft == name) {
            recipient.activeDraft = name;
            recipient.lastChange = change_;
        }
    }
    const auto& op = request.at("op");
    // Project reads change only when a native destination changes. Saving a
    // checkpoint, moving focus and opening a tab have no dependency effects.
    const bool firstEdit = (op == "open" && request.contains("commands")) ||
                           (op == "npc_model" && !result.at("reused") && result.at("history_cursor") != 0) ||
                           (op == "asset" && request.at("arguments").at("family") == "region");
    if (!firstEdit && op != "apply" && op != "reset_definition" && op != "undo" && op != "redo" &&
        op != "discard_document" && op != "abandon_document" && op != "expand_world") return;
    if (!removed && !drafts_.at(name)->npcLink && !nativeDocumentKey(drafts_.at(name)->target)) return;
    ++projectRevision_;
    workingView_ = {};
    // Reverse references are bounded. Invalidate conservatively rather than
    // leaving an undiscovered dependent with an older texture or geometry.
    for (auto& [other, item] : drafts_) {
        if (item->delivered) continue;
        if (other != name) ++item->previewRevision;
        if (item->capture && (other != name || item->resolvedWorld)) item->captureNeedsRefresh = true;
    }
}

ProjectView Workspace::committedProjectView() const {
    if (journalFailed_) throw std::runtime_error("Forge journal requires recovery");
    ProjectView view;
    view.revision = history_.entries.size();
    view.cache = overlay_ ? std::shared_ptr<const cache::Cache>(overlay_, &overlay_->cache)
                          : std::make_shared<const cache::Cache>(source_);
    return view;
}

ProjectView Workspace::projectView() const {
    if (journalFailed_) throw std::runtime_error("Forge journal requires recovery");
    if (workingView_.cache) return workingView_;

    auto view = committedProjectView();
    view.revision = projectRevision_;
    std::vector<const Draft*> edits;
    std::set<std::string> seen;
    // World writes compare the committed definition tables. Install edited
    // definitions afterwards. Temporary IDs have no native record to shadow.
    for (const auto family : {"world", "image", "model", "frame_set", "definition"}) {
        for (const auto& [name, item] : drafts_) {
            if (item->delivered || !item->historyCursor || liveDraftPolicy(item->target).family != family ||
                !nativeDocumentKey(item->target)) continue;
            if (!seen.insert(item->documentId).second) {
                view.diagnostics.push_back("Multiple legacy edits for " + item->documentId + ", omitted " + name);
                continue;
            }
            edits.push_back(item.get());
        }
    }
    if (!edits.empty()) {
        auto preview = std::make_shared<Overlay>(options_.state, cache());
        // A failed Store update may have touched more than one file. Abandon
        // that entire candidate and retry only the other native documents.
        while (!edits.empty()) {
            const Draft* writing = nullptr;
            try {
                preview->cache.editStaged([&](const cache::Cache& destination) {
                    for (const auto* item : edits) {
                        writing = item;
                        std::visit([&](const auto& session) {
                            using T = std::decay_t<decltype(session)>;
                            if constexpr (std::is_same_v<T, std::monostate>)
                                throw std::logic_error("Missing live session");
                            else if constexpr (std::is_same_v<T, std::unique_ptr<WorldInspection>>)
                                session->session().writePreview(destination);
                            else
                                writeWorkingAsset(destination, item->target, *session);
                        }, item->session);
                        writing = nullptr;
                    }
                }, [](const cache::Cache&) {});
                std::ofstream marker(preview->cache.list().front().path.parent_path() / ".eldoria-immutable-base");
                if (!(marker << "Read-only Forge working snapshot\n"))
                    throw std::runtime_error("Cannot protect working snapshot");
                view.cache = std::shared_ptr<const cache::Cache>(preview, &preview->cache);
                break;
            } catch (const std::exception& issue) {
                if (!writing) throw;
                view.diagnostics.push_back(writing->documentId + ": " + issue.what());
                std::erase(edits, writing);
            }
        }
    }
    for (const auto& [name,item] : drafts_) {
        if (item->delivered || !item->npcLink || !item->historyCursor) continue;
        const auto& link = *item->npcLink;
        try {
            link.check(*npc::NpcStore(*view.cache).read(link.npc));
            auto model = item->get<ModelSession>().compileWithReport().model;
            view.npcOverrides[link.npc][{link.head,link.slot}] = {
                name,std::make_shared<const assets::model::Model>(std::move(model))};
        } catch (const std::exception& issue) {
            view.diagnostics.push_back(item->documentId + ": " + issue.what());
        }
    }
    workingView_ = std::move(view);
    return workingView_;
}

Json Workspace::inspectProject(const Json& input, const std::string& agent) {
    auto request = input;
    auto& args = request.at("arguments");
    const auto preview = args.contains("preview_id") ? number(args.at("preview_id"),UINT64_MAX) : 0;
    if (args.contains("preview_id")) {
        if (!preview || (args.contains("view") && args.at("view") != "preview"))
            error(ErrorKind::Recipe,"Choose preview_id alone to inspect a linked scene");
        args.erase("preview_id");
        args["view"] = "preview";
    }
    const auto& arguments = request.at("arguments");
    if (arguments.contains("project_revision") && number(arguments.at("project_revision"),UINT64_MAX) != projectRevision_)
        error(ErrorKind::Conflict, "Project changed before inspection. Refresh the selection.");
    const auto layer = arguments.value("view", "working");
    ProjectView working;
    const cache::Cache* selected = nullptr;
    if (preview) {
        working = previewView(preview,agent);
        selected = working.cache.get();
    } else if (layer == "source") selected = &source_;
    else if (layer == "committed") selected = &cache();
    else if (layer == "working") {
        working = projectView();
        selected = working.cache.get();
    } else error(ErrorKind::Recipe, "Expected working, committed or source view");
    Json result;
    if (request.at("query") == "npc") {
        const auto& args = request.at("arguments");
        const auto npcId = number<std::uint16_t>(args.at("id"),65535);
        result = inspectNpc(*selected,args,projectRevision_,sourceSnapshot_,working.npcOverrides[npcId],
                            &working.npcOverrides);
        // An editable draft can contain several meshes and polygonal faces.
        // Preserve its real edit identities instead of the reimported native IDs.
        if (layer == "working" && result.contains("selection") && result.at("selection").is_object()) {
            auto& hit = result.at("selection");
            const auto model = hit.at("model").get<std::uint16_t>();
            std::optional<std::string> name;
            if (hit.contains("draft") && hit.at("draft").is_string()) name = hit.at("draft").get<std::string>();
            else name = editorDocument(ModelTarget{StoredModel{model}});
            if (name) {
                const auto& item = *drafts_.at(*name);
                if (std::ranges::any_of(working.diagnostics,[&](const auto& problem) {
                        return problem.starts_with(item.documentId + ": ");
                    })) error(ErrorKind::Conflict,"Working model preview is unavailable for this selection");
                hit["draft"] = *name;
                hit["revision"] = item.revision;
                hit["generation"] = item.authority.generation;
                if (hit.contains("face") && hit.at("face").is_number_unsigned()) {
                    // Copying a shared draft reimports its native triangles.
                    // Those IDs can differ from its authored polygon IDs.
                    if (!item.npcLink) hit["native_copy"] = hit.at("editable");
                    hit.erase("editable");
                    const auto& doc = item.get<ModelSession>().draft().document;
                    if (const auto face = graphics::compiledFace(doc,hit.at("face").get<std::size_t>()))
                        hit["editable"] = {{"identity","draft"},{"node",face->node},{"mesh",face->mesh},
                            {"face",face->face},{"material",face->material ? Json(*face->material) : Json(nullptr)}};
                }
            }
        }
    } else if (request.at("query") == "binary") result = inspectBinary(*selected,arguments);
    else result = inspectProjectAssets(*selected,request);
    return {{"ok",true}, {"view",layer}, {"profile",NativeProfile}, {"source_snapshot",sourceSnapshot_},
            {"project_revision",projectRevision_}, {"diagnostics",working.diagnostics},{"result",std::move(result)}};
}


void Workspace::save(const Json& entry) {
    const diag::Scope profile(diag::Stage::JournalWrite);
    const auto bytes = entry.dump() + '\n';
    const auto offset = ::lseek(journal_.get(), 0, SEEK_END);
    if (offset < 0 || static_cast<std::size_t>(offset) + bytes.size() > MaxJournal) {
        // Isolated candidates have not been installed yet. A rejected candidate
        // must leave the live head available for smaller edits and inspection.
        if (offset >= 0 && entry.contains("request")) {
            const auto& action = entry.at("request").at("op");
            if (isProjectCommit(action))
                error(ErrorKind::Operation,"Commit exceeds remaining Forge journal capacity. Inspect publication.journal_bytes and use a smaller set.");
            if (action == "asset" || action == "open")
                error(ErrorKind::Operation,"The asset exceeds the remaining Forge journal capacity");
        }
        journalFailed_ = true;
        throw std::runtime_error("Forge journal reached its storage limit");
    }
    const auto rollback = [&] {
        journalFailed_ = true;
        if (::ftruncate(journal_.get(),offset) || ::fsync(journal_.get()))
            throw std::runtime_error("Forge journal write outcome unknown. Restart and inspect the request ID.");
    };
    std::size_t total = 0;
    while (total != bytes.size()) {
        const auto written = ::write(journal_.get(), bytes.data() + total, bytes.size() - total);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) {
            rollback();
            throw std::runtime_error("Cannot append Forge journal");
        }
        total += static_cast<std::size_t>(written);
    }
    if (::fsync(journal_.get()) != 0) {
        rollback();
        throw std::runtime_error("Cannot sync Forge journal");
    }
}

void Workspace::recover() {
    const diag::Scope profile(diag::Stage::Recovery);
    std::uint64_t replayed = 0;
    auto header = Json{{"format", "eldoria.forge.live.journal"}, {"version", 2},
        {"source_snapshot", sourceSnapshot_}, {"world_builder", options_.worldBuilder},
        {"project",options_.project.string()}};
    const auto length = ::lseek(journal_.get(), 0, SEEK_END);
    if (length < 0 || length > MaxJournal) throw std::runtime_error("Invalid Forge journal size");
    if (length == 0) {
        save(header);
        syncDirectory(options_.state);
        syncDirectory(options_.state.parent_path());
        return;
    }
    std::ifstream stream(options_.state / "journal.jsonl");
    std::string line;
    if (!std::getline(stream,line) || stream.eof()) throw std::runtime_error("Incomplete Forge journal header");
    const auto stored = Json::parse(line);
    const bool legacy = stored.at("version") == 1;
    if (legacy) header["version"] = 1;
    if (!stored.at("version").is_number_unsigned() || stored != header) {
        throw std::runtime_error("Forge journal requires its original cache snapshot and world builder");
    }
    auto complete = stream.tellg();
    while (std::getline(stream, line) && !stream.eof()) {
        complete = stream.tellg();
        const auto entry = Json::parse(line);
        const auto version = entry.contains("version") ? entry.at("version") : Json(1u);
        if (!version.is_number_unsigned() || (version != 1 && version != 2) || (version == 1 && !legacy))
            throw std::runtime_error("Unsupported Forge journal entry version");
        ++replayed;
        const auto name = entry.at("agent").get<std::string>();
        const auto action = entry.at("action");
        if (action == "join") {
            if (entry.value("local_editor",false)) {
                if (!localEditor_.empty() || agents_.contains(name))
                    throw std::runtime_error("Conflicting local Forge identity");
                localEditor_ = name;
            }
            agents_.emplace(name, Agent{entry.at("token").get<std::string>(), {}});
            ++change_;
        } else if (action == "change") {
            const auto& request = entry.at("request");
            const auto& saved = entry.at("result");
            const bool didChange = saved.value("ok", false);
            if (didChange) {
                // Older journals may contain two differently named drafts of one native asset.
                // Preserve their original routing, including later edits to either name.
                auto next = isProjectCommit(request.at("op")) ? stageCommit(name,request) : nullptr;
                std::unique_ptr<Draft> asset;
                auto result = next ? next->receipt : request.at("op") == "asset" ? prepareAsset(name,request,asset)
                    : request.at("op") == "open" ? prepareOpen(name,request,asset,!saved.contains("document_id"))
                    : change(name,request,nullptr,&saved);
                if (result.contains("category") || result.at("revision") != saved.at("revision") ||
                    (request.at("op") == "gameplay" &&
                     (result.at("gameplay_commit_revision") != saved.at("gameplay_commit_revision") ||
                      result.at("owner") != saved.at("owner"))) ||
                    (saved.contains("draft") && result.at("draft") != saved.at("draft")) ||
                    (saved.contains("generation") && result.at("generation") != saved.at("generation")) ||
                    (saved.contains("affected_regions") && result.at("affected_regions") != saved.at("affected_regions")) ||
                    (saved.contains("handoff") && result.at("handoff") != saved.at("handoff")) ||
                    (result.contains("assets") && result.at("assets") != saved.at("assets")) ||
                    (next && version == 2 && (result.at("commit_revision") != saved.at("commit_revision") ||
                     result.at("candidate_snapshot") != saved.at("candidate_snapshot") ||
                     result.at("members") != saved.at("members")))) {
                    throw std::runtime_error("Accepted Forge command differs during recovery");
                }
                if (next) install(*next);
                if (asset) installAsset(result,std::move(asset));
                noteChange(name, request, result);
            }
            const auto id = request.at("id").get<std::string>();
            if (didChange) accepted_.emplace(std::pair{name, id}, Record{request, saved});
        } else throw std::runtime_error("Unknown Forge journal action");
    }
    if (static_cast<std::streamoff>(complete) != length &&
        (::ftruncate(journal_.get(), static_cast<off_t>(complete)) != 0 || ::fsync(journal_.get()) != 0)) {
        throw std::runtime_error("Cannot repair the incomplete Forge journal tail");
    }
    diag::Operation::count("recovery_records", replayed);
}

std::string Workspace::playtestAgent(const Json& request) {
    if (journalFailed_) throw std::runtime_error("Forge journal requires recovery");
    if (!request.contains("session") || !request.at("session").is_string() ||
        request.at("session").get_ref<const std::string&>().size() > 64)
        error(ErrorKind::Conflict, "Join Forge before requesting a playtest");
    return authenticate(request);
}

std::string Workspace::authenticate(const Json& request) {
    const auto key = request.at("session").get<std::string>();
    for (auto& [name, agent] : agents_) {
        if (agent.token == key) {
            const auto now = Clock::now();
            diag::Operation::agent(name);
            if (diag::Operation::enabled() && (!agent.seen || now - *agent.seen >= std::chrono::seconds(90))) {
                if (agent.diagnosedConnected) diag::Operation::connect(name, "inactive");
                diag::Operation::connect(name, "reconnected");
                agent.diagnosedConnected = true;
            }
            agent.seen = now;
            return name;
        }
    }
    error(ErrorKind::Conflict, "Unknown agent session token");
}

Json Workspace::status() const {
    if (journalFailed_) throw std::runtime_error("Forge journal failed; restart the service to recover durable state");
    Json agents = Json::array();
    const auto now = Clock::now();
    for (const auto& [name, agent] : agents_) {
        const bool connected = agent.seen && now - *agent.seen < std::chrono::seconds(90);
        if (!connected && agent.diagnosedConnected && diag::Operation::enabled()) {
            diag::Operation::connect(name, "inactive");
            agent.diagnosedConnected = false;
        }
        agents.push_back({{"agent", name}, {"connected", connected}, {"last_change",agent.lastChange},
            {"last_handoff",agent.lastHandoff}, {"active_draft", agent.activeDraft ? Json(*agent.activeDraft) : Json(nullptr)}});
    }
    auto drafts = Json::object();
    std::size_t active = 0;
    for (const auto& [name, item] : drafts_) {
        drafts[name] = item->summary();
        if (!item->delivered) ++active;
    }
    auto requests = Json::array();
    for (const auto& [_,request] : handoffRequests_) {
        const auto found = drafts_.find(request.at("draft").get<std::string>());
        if (found == drafts_.end() || found->second->delivered) continue;
        const auto& doc = *found->second;
        if (doc.authority.owner != request.at("owner").get<std::string>() || doc.revision != request.at("revision").get<std::uint64_t>() ||
            doc.authority.generation != request.at("generation").get<std::uint64_t>()) continue;
        requests.push_back(request);
    }
    struct stat journalInfo{};
    if (::fstat(journal_.get(), &journalInfo) != 0)
        throw std::runtime_error("Cannot read Forge journal capacity");
    return {{"ok", true}, {"version", 1}, {"change", change_}, {"source_snapshot", sourceSnapshot_},
        {"publication",{{"steps",history_.steps.size()},{"bytes",history_.planBytes},
            {"max_bytes",PublicationPlan::MaxBytes},{"max_steps_per_commit",PublicationPlan::MaxStepsPerCommit},
            {"journal_bytes",journalInfo.st_size},{"max_journal_bytes",MaxJournal}}},
        {"project",options_.project.string()}, {"profile",NativeProfile}, {"project_revision",projectRevision_},
        {"commit_revision",history_.entries.size()}, {"commits",history_.entries},
        {"committed_snapshot",history_.steps.empty() ? sourceSnapshot_ : history_.snapshot},
        {"can_compensate",!history_.active.empty()},
        {"compensation_target",history_.active.empty() ? Json(nullptr) : history_.latest().at("commit_revision")},
        {"compensation_owner",history_.active.empty() ? Json("") : history_.latest().at("agent")},
        {"ready_for_release",!history_.steps.empty() && !options_.project.empty()},
        {"linked_previews",previewList()},{"active_documents",active}, {"max_active_documents",MaxActiveDocuments}, {"local_editor",localEditor_}, {"world_builder", options_.worldBuilder}, {"world", world_ ? Json(*world_) : Json(nullptr)},
        {"agents", std::move(agents)}, {"drafts", std::move(drafts)}, {"handoff_requests",std::move(requests)}, {"gameplay_documents", gameplay_.status()}};
}

Workspace::Draft& Workspace::draft(const Json& request) {
    return const_cast<Draft&>(std::as_const(*this).draft(request));
}

const Workspace::Draft& Workspace::draft(const Json& request) const {
    auto name = request.value("draft", world_.value_or(""));
    const auto found = drafts_.find(name);
    if (found == drafts_.end()) error(ErrorKind::Target, "Forge draft is absent: " + name);
    restoreSealed(*found->second);
    return *found->second;
}

std::unique_ptr<Workspace::Draft> Workspace::makeDraft(const cache::Cache& cache, std::string owner,
    const Json& input, const std::vector<PublishedAsset>& assets, const std::vector<std::size_t>& transactions) const {
    const diag::Scope profile(diag::Stage::AssetLoad);
    auto draft = std::make_unique<Draft>();
    draft->authority.owner = std::move(owner);
    draft->journal = input;
    auto sequence = parseRecipe(recipe(input.at("target")), assets);
    draft->target = sequence.target;
    std::visit([&](const auto& target) {
        using T = std::decay_t<decltype(target)>;
        if constexpr (std::is_same_v<T, WorldTarget>) {
            draft->session = std::make_unique<WorldInspection>(cache, sequence);
            draft->capture = std::make_unique<WorldCapture>(cache, draft->get<WorldInspection>());
        } else if constexpr (std::is_same_v<T, ModelTarget>) {
            draft->session = std::make_unique<ModelSession>(cache, target);
        } else if constexpr (std::is_same_v<T, ImageTarget>) {
            draft->session = std::make_unique<ImageSession>(cache, target);
        } else if constexpr (std::is_same_v<T, DefinitionTarget>) {
            draft->session = std::make_unique<DefinitionSession>(cache, target);
        } else {
            const assets::animation::FrameStore frames(cache);
            draft->session = std::make_unique<animation::FrameSession>(frames, target);
        }
    }, sequence.target);
    const auto& commands = input.at("commands");
    std::size_t first = 0;
    for (const auto count : transactions) {
        auto batch = Json::array();
        for (std::size_t i = 0; i < count; ++i) batch.push_back(commands.at(first++));
        draft->execute(parseBatch(draft->target,input.at("target"),std::move(batch),assets));
    }
    if (first != commands.size()) throw std::logic_error("Live Forge transaction boundaries are incomplete");
    draft->transactions = transactions;
    draft->historyCursor = transactions.size();
    return draft;
}

void Workspace::checkAssetSource(const Json& args) const {
    if (args.contains("project_revision") && number(args.at("project_revision"),UINT64_MAX) != projectRevision_)
        error(ErrorKind::Conflict,"Project changed. Refresh the asset selection.");
    if (!args.contains("source_draft")) {
        if (args.contains("revision") && args.at("family") != "region")
            error(ErrorKind::Recipe,"Use project_revision for a native asset or specify source_draft");
        return;
    }
    const auto& item = draft({{"draft",identifier(args.at("source_draft"))}});
    if (args.at("family") != assetFamily(item.target))
        error(ErrorKind::Target,"The source document belongs to another family");
    if (args.contains("revision") && number(args.at("revision"),UINT64_MAX) != item.revision)
        error(ErrorKind::Conflict,"The source document changed. Refresh the asset selection.");
}

Json Workspace::exportAsset(const Json& args) const {
    checkAssetSource(args);
    Json result;
    if (args.at("family") == "region" && !args.contains("source_draft") && args.contains("revision")) {
        const auto world = worldRevision(number<std::uint16_t>(args.at("id"),65535));
        if (!world || world->revision != number(args.at("revision"),UINT64_MAX))
            error(ErrorKind::Conflict,"World revision changed");
    }
    if (args.at("family") == "binary" || args.at("family") == "midi") {
        const auto layer = args.value("view","working");
        if (layer == "working") {
            const auto working = projectView();
            if (!working.diagnostics.empty())
                error(ErrorKind::Conflict,"Resolve the working preview diagnostics or export the committed or source view");
            result = encodeSnapshotExport(*working.cache,args);
        } else if (layer == "committed") result = encodeSnapshotExport(cache(),args);
        else if (layer == "source") result = encodeSnapshotExport(source_,args);
        else error(ErrorKind::Recipe,"Expected working, committed or source view");
        result["view"] = layer;
    } else if (args.value("format","") == "recipe") {
        for (const auto& [key,value] : args.items()) {
            if (key != "family" && key != "source_draft" && key != "format" && key != "revision" &&
                key != "project_revision" && !(key == "id" && args.at("family") == "region"))
                error(ErrorKind::Recipe,"Unexpected recipe export argument " + key);
        }
        const auto& item = draft({{"draft",identifier(args.at("source_draft"))}});
        // The active recipe contains the staged source and only applied edits.
        const auto input = item.delivered ? item.sealedRecipe : resolvePublicationRecipe(item.activeRecipe(),assets_);
        const auto text = input.dump(2) + "\n";
        result = {{"format","recipe"},{"revision",item.revision},
                  {"output",StagedInput{"recipe",{text.begin(),text.end()}}.describe()}};
    } else result = encodeAssetExport(*this,args);
    result["project_revision"] = projectRevision_;
    result["ok"] = true;
    return result;
}

Json Workspace::modelCopyRecipe(const std::string& name) const {
    const auto& item = draft({{"draft",name}});
    const auto* target = std::get_if<ModelTarget>(&item.target);
    if (!target) error(ErrorKind::Target,"Choose a model document");
    auto input = item.delivered ? item.sealedRecipe : resolvePublicationRecipe(item.activeRecipe(),assets_);
    auto& base = input["target"];
    if (std::holds_alternative<ImportedModel>(*target)) {
        // A replacement imported over an existing ID becomes a new model.
        base.erase("replace");
    } else if (const auto* stored = std::get_if<StoredModel>(target)) {
        const auto& original = item.delivered
            ? (item.historicalBase ? item.historicalBase->cache : source_) : cache();
        const auto model = assets::model::ModelStore(original).read(stored->id);
        base = {{"type","new_model"},{"source_native",nativeModelHex(*model)}};
    } else if (std::holds_alternative<FittedModel>(*target)) {
        // A fitted model depends on two source identities. Freeze the result.
        const auto model = item.get<ModelSession>().compileWithReport().model;
        return recipe({{"type","new_model"},{"source_native",nativeModelHex(model)}});
    }
    return input;
}

Json Workspace::prepareAsset(const std::string& agent, const Json& request, std::unique_ptr<Draft>& candidate) {
    const auto& args = request.at("arguments");
    checkAssetSource(args);
    const auto action = request.at("action").get<std::string>();
    const bool world = args.at("family") == "region";
    const auto requested = identifier(request.at("draft"));
    const bool independent = world && args.value("document",false);
    const bool extending = world && (independent ? drafts_.contains(requested) : world_.has_value());
    const auto name = extending && !independent ? *world_ : requested;
    const Draft* previous = extending ? drafts_.at(name).get() : nullptr;
    if (previous && (previous->delivered || !std::holds_alternative<WorldTarget>(previous->target) ||
                     (independent && !previous->independentWorld)))
        error(ErrorKind::Conflict,"Choose the name of an independent map document");
    if (!previous && world && args.contains("revision"))
        error(ErrorKind::Conflict,"There is no current world to extend");
    if (previous) {
        previous->authority.checkGeneration(request,agent == localEditor_);
        if (!args.contains("revision") && !args.contains("project_revision"))
            error(ErrorKind::Conflict,"Inspect the current world revision before adding a region");
        if (args.contains("revision") && number(args.at("revision"),UINT64_MAX) != previous->revision)
            error(ErrorKind::Conflict,"World revision changed");
        if (previous->authority.owner != agent && (independent || agent != localEditor_))
            error(ErrorKind::Conflict,"Only the world controller can add a region");
    } else {
        if (world && !independent && agent != options_.worldBuilder && agent != localEditor_)
            error(ErrorKind::Conflict,"Only the designated builder or editor can open the world");
        if (drafts_.contains(name) || discardedDocuments_.contains(name))
            error(ErrorKind::Conflict,"Forge draft name is unavailable");
        if (std::ranges::count_if(drafts_,[](const auto& pair){return !pair.second->delivered;}) >= MaxActiveDocuments)
            error(ErrorKind::Conflict,"Active draft limit reached. Commit or abandon a draft before creating another");
    }

    // Construct a candidate before installing the tab or expanding a world.
    // An invalid second region payload cannot alter the previous target or redo stack.
    auto prepared = assetRecipe(*this,action,args);
    auto input = previous ? previous->activeRecipe() : recipe(prepared.at("target"));
    std::vector<std::size_t> batches;
    if (previous) {
        auto& regions = input["target"]["regions"];
        for (const auto& id : prepared.at("target").at("regions"))
            if (std::ranges::find(regions,id) == regions.end()) regions.push_back(id);
        if (regions.size() > 16) error(ErrorKind::Target,"A world supports at most 16 open regions");
        batches.assign(previous->transactions.begin(),previous->transactions.begin()+previous->historyCursor);
    }
    const auto& commands = prepared.at("commands");
    if (!commands.empty()) {
        for (const auto& command : commands) input["commands"].push_back(command);
        batches.push_back(commands.size());
    }
    if (input.at("commands").size() > MaxCommands) error(ErrorKind::Recipe,"Asset recipe command limit exceeded");
    requireSelfContained(input);
    const auto target = parseRecipe(recipe(input.at("target")),assets_).target;
    if (world) checkWorldClaims(std::get<WorldTarget>(target),name,independent);
    candidate = makeDraft(cache(),agent,input,assets_,batches);
    Json notice;
    if (previous) {
        candidate->inheritDocumentState(*previous);
        candidate->historyPolicy = previous->historyPolicy;
        candidate->transactionAuthors.assign(previous->transactionAuthors.begin(),
                                              previous->transactionAuthors.begin()+previous->historyCursor);
        candidate->shared = previous->shared;
        candidate->focus = previous->focus;
        candidate->revision = previous->revision;
        candidate->previewRevision = previous->previewRevision;
        const auto id = commands.at(0).at("id").get<std::uint16_t>();
        notice = candidate->authority.authorizeEdit(name,agent,localEditor_,candidate->shared,{id});
    } else {
        if (!world && nativeDocumentKey(candidate->target))
            error(ErrorKind::Target,"Creation requires a fresh asset identity");
        candidate->documentId = documentIdentity(NativeProfile,sourceSnapshot_,candidate->target,name);
        candidate->independentWorld = independent;
        if (independent) candidate->documentId += "/" + name;
        candidate->documentLifecycle.open(!world || independent);
        candidate->shared = world && !independent;
    }
    if (!commands.empty()) {
        candidate->transactionAuthors.push_back(agent);
        ++candidate->revision;
        ++candidate->previewRevision;
        candidate->markDocumentEdit(agent);
    }
    auto result = candidate->summary();
    result["draft"] = name;
    result["reused"] = extending;
    if (world) result["changed_regions"] = Json::array({args.at("id")});
    if (!notice.is_null()) result["handoff"] = std::move(notice);
    return result;
}

void Workspace::installAsset(const Json& result, std::unique_ptr<Draft> candidate) {
    const auto name = result.at("draft").get<std::string>();
    if (std::holds_alternative<WorldTarget>(candidate->target) && !candidate->independentWorld) world_ = name;
    drafts_.insert_or_assign(name,std::move(candidate));
}

Json Workspace::openNpcModel(const std::string& agent, const Json& request) {
    const auto name = identifier(request.at("draft"));
    const auto& args = request.at("arguments");
    const auto link = NpcModelLink::read(args,projectRevision_);
    const bool shared = args.value("scope","private") == "shared";
    const auto view = projectView();
    const auto definition = npc::NpcStore(*view.cache).read(link.npc);
    link.check(*definition);
    if (args.contains("pose_id") || args.contains("face") || args.contains("capture")) {
        auto selection = args;
        selection.erase("model");
        selection.erase("scope");
        selection.erase("commands");
        const auto picked = inspectProject({{"query","npc"},{"arguments",selection}},agent).at("result").at("selection");
        if (!picked.is_object() || picked.at("slot") != link.slot || picked.at("model") != link.model ||
            picked.at("part") != (link.head ? "head" : "body"))
            error(ErrorKind::Conflict,"The visible NPC component changed. Pick again.");
    }

    const auto reuse = [&](const std::string& existing, const Draft& item) {
        if (args.contains("commands"))
            error(ErrorKind::Conflict,"The component already has a draft. Apply at its current revision.");
        if (item.authority.owner != agent && agent != localEditor_ && !item.shared)
            error(ErrorKind::Conflict,"The component already has a private draft");
        auto result = item.summary();
        result["draft"] = existing;
        result["reused"] = true;
        return result;
    };

    // A visible private edit takes precedence over any older, undone copies.
    for (const auto& [existing,item] : drafts_) {
        if (item->delivered || !item->historyCursor || !item->npcLink || !item->npcLink->sameSlot(link)) continue;
        item->npcLink->check(*definition);
        if (shared)
            error(ErrorKind::Conflict,"Resolve the private edit before editing this occurrence as shared");
        const auto found = view.npcOverrides.find(link.npc);
        if ((args.contains("face") || args.contains("x")) &&
            (found == view.npcOverrides.end() || !found->second.contains({link.head,link.slot})))
            error(ErrorKind::Conflict,"Resolve the private preview before picking a face");
        return reuse(existing,*item);
    }

    Json target = {{"type","model"},{"id",link.model}};
    if (!shared) {
        checkNpcAuthority(link.npc,agent);
        const auto snapshot = npcModelSnapshot(view,link.model);
        for (const auto& [existing,item] : drafts_) {
            if (item->delivered || item->historyCursor || !item->npcLink || !item->npcLink->sameSlot(link) ||
                item->npcLink->model != link.model || item->journal.at("target").at("source_native") != snapshot)
                continue;
            return reuse(existing,*item);
        }
        target = {{"type","new_model"},{"source_native",snapshot}};
    }
    std::unique_ptr<Draft> candidate;
    auto result = prepareOpen(agent,{{"op","open"},{"draft",name},{"target",std::move(target)},
                                     {"document",true},{"shared",shared}},candidate);
    if (candidate) installAsset(result,std::move(candidate));
    if (result.at("reused")) {
        if (args.contains("commands"))
            error(ErrorKind::Conflict,"Model already open. Apply at its current revision.");
        return result;
    }

    // Opening with a command array is one accepted journal record. On any
    // validation error no draft, reference, native ID or revision survives.
    try {
        auto& item = *drafts_.at(name);
        if (!shared) item.npcLink = link;
        result = item.summary();
        if (args.contains("commands")) {
            result = change(agent,{{"op","apply"},{"draft",name},{"revision",0u},
                                   {"commands",args.at("commands")}},nullptr);
            if (result.contains("category")) {
                drafts_.erase(name);
                return result;
            }
        }
        result["draft"] = name;
        result["reused"] = false;
        return result;
    } catch (...) {
        drafts_.erase(name);
        throw;
    }
}

std::string Workspace::npcModelSnapshot(const ProjectView& view, std::uint16_t model) const {
    if (const auto pending = editorDocument(ModelTarget{StoredModel{model}})) {
        const auto& base = *drafts_.at(*pending);
        if (std::ranges::any_of(view.diagnostics,[&](const auto& problem) {
                return problem.starts_with(base.documentId + ": ");
            })) error(ErrorKind::Conflict,"Resolve the source model preview before editing a component");
    }
    return nativeModelHex(*assets::model::ModelStore(*view.cache).read(model));
}

void Workspace::checkNpcActivation(const Draft& item, const std::string& agent) const {
    const auto& link = *item.npcLink;
    checkNpcAuthority(link.npc,agent);
    const auto view = projectView();
    link.check(*npc::NpcStore(*view.cache).read(link.npc));
    if (item.historyCursor) return;

    // Undo releases the occurrence. Redo, checkpoint restore and the first
    // edit must all reacquire it against the same native model snapshot.
    for (const auto& [name,other] : drafts_) {
        if (!other->delivered && other->historyCursor && other->npcLink && other->npcLink->sameSlot(link))
            error(ErrorKind::Conflict,"A different private edit now owns the NPC component");
    }
    if (item.journal.at("target").at("source_native") != npcModelSnapshot(view,link.model))
        error(ErrorKind::Conflict,"The source model changed. Reopen the NPC component.");
}

void Workspace::checkNpcAuthority(std::uint16_t id, const std::string& agent) const {
    const auto doc = editorDocument(DefinitionTarget{DefinitionFamily::Npc,id,{}});
    if (!doc) return;
    const auto& parent = *drafts_.at(*doc);
    if (parent.authority.owner != agent &&
        (!parent.shared || parent.authority.displaced.contains(agent)))
        error(ErrorKind::Conflict,"Obtain control of the NPC definition before changing its model links");
}

void Workspace::checkNpcLinks(const Draft& parent) const {
    const auto* target = std::get_if<DefinitionTarget>(&parent.target);
    if (!target || target->family != DefinitionFamily::Npc || !target->id) return;
    const auto& value = std::get<npc::NpcDefinition>(parent.get<DefinitionSession>().draft());
    for (const auto& [name,model] : drafts_) {
        if (model->delivered || !model->historyCursor || !model->npcLink || model->npcLink->npc != *target->id)
            continue;
        const auto& link = *model->npcLink;
        link.check(value);
        // A shorter repeated list can put an indistinguishable sibling in
        // the same slot. Require the linked edit to be resolved first.
        const auto document = editorDocument(*target);
        if (!document) continue;
        const auto& prior = std::get<npc::NpcDefinition>(drafts_.at(*document)->get<DefinitionSession>().draft());
        const auto& before = link.head ? prior.headModelIds : prior.modelIds;
        const auto& after = link.head ? value.headModelIds : value.modelIds;
        if (after.size() < before.size() && std::ranges::count(before,link.model) > 1)
            error(ErrorKind::Conflict,"Resolve the private model edit before removing a repeated NPC reference");
    }
}

Json Workspace::prepareOpen(const std::string& agent, const Json& request,
                            std::unique_ptr<Draft>& candidate, bool legacyOpen) {
    const auto name = identifier(request.at("draft"));
    auto input = recipe(request.at("target"));
    requireSelfContained(input);
    const auto target = parseRecipe(input, assets_).target;
    const bool world = std::holds_alternative<WorldTarget>(target);
    const bool independent = world && request.value("document",false);
    if (world && !independent && agent != options_.worldBuilder && agent != localEditor_)
        error(ErrorKind::Conflict, "Only the designated world builder can open the shared world draft");
    const bool shared = request.value("shared", false);
    const bool document = request.value("document", false);
    const bool editing = request.contains("commands");
    if (request.contains("project_revision") && number(request.at("project_revision"),UINT64_MAX)!=projectRevision_)
        error(ErrorKind::Conflict,"Project changed before opening the draft");
    if (editing) {
        const auto* image = std::get_if<ImageTarget>(&target);
        const auto* frames = std::get_if<animation::FrameTarget>(&target);
        const bool nativeImage = image && (std::holds_alternative<TextureTarget>(*image) ||
                                            std::holds_alternative<SpriteTarget>(*image));
        if (!nativeImage && !(frames && frames->fileId))
            error(ErrorKind::Target,"A first edit requires a native texture, sprite or frame set");
        if (!request.contains("project_revision"))
            error(ErrorKind::Conflict,"Inspect the project revision before starting an edit");
        const auto& commands = request.at("commands");
        if (!commands.is_array() || commands.empty() || commands.size() > MaxCommands)
            error(ErrorKind::Recipe,"Expected a nonempty first edit transaction");
        input["commands"] = commands;
        requireSelfContained(input);
    }
    const auto& policy = liveDraftPolicy(target);
    if (shared && !policy.shared)
        error(ErrorKind::Target, "This draft family does not support shared editing");
    if (document && !policy.document)
        error(ErrorKind::Target, "Document checkpoints require an asset draft");

    // Resolve the native identity before charging a slot or constructing a session.
    const auto key = nativeDocumentKey(target);
    if (world && independent) {
        const auto& requested = std::get<WorldTarget>(target);
        if (requested.regions.empty() || requested.regions.size() > 16)
            error(ErrorKind::Target,"A map document requires one to sixteen regions");
        const auto match = editorDocument(target);
        if (match) {
            const auto& doc = *drafts_.at(*match);
            if (doc.authority.owner != agent && !doc.shared && agent != localEditor_)
                error(ErrorKind::Conflict,"Region belongs to map document " + *match + " owned by " + doc.authority.owner);
            if (name != *match && (drafts_.contains(name) || discardedDocuments_.contains(name)))
                error(ErrorKind::Conflict,"Forge draft name is unavailable");
            auto result = doc.summary();
            result["draft"] = *match;
            result["reused"] = true;
            return result;
        }
        checkWorldClaims(requested,name,independent);
    }
    if (key && !legacyOpen && !independent) {
        const auto id = documentIdentity(NativeProfile, sourceSnapshot_, target, name);
        std::optional<std::string> match;
        for (const auto& [existing, doc] : drafts_) {
            if (doc->delivered || doc->documentId != id) continue;
            if (match) error(ErrorKind::Conflict, "Multiple legacy drafts exist for this native asset");
            match = existing;
        }
        if (match) {
            if (editing) error(ErrorKind::Conflict,"Asset already open. Apply at its current revision.");
            const auto& doc = *drafts_.at(*match);
            if (doc.authority.owner != agent && !doc.shared && agent != localEditor_)
                error(ErrorKind::Conflict, "The native asset already has a private draft");
            if (name != *match && (drafts_.contains(name) || discardedDocuments_.contains(name)))
                error(ErrorKind::Conflict, "Forge draft name is unavailable");
            if (world) {
                const auto& current = std::get<WorldTarget>(doc.target).regions;
                for (const auto id : std::get<WorldTarget>(target).regions) {
                    if (std::ranges::find(current, id) == current.end())
                        error(ErrorKind::Conflict, "Use expand_world on " + *match + " at revision " +
                            std::to_string(doc.revision) + " to include more regions");
                }
            }
            auto result = doc.summary();
            result["draft"] = *match;
            result["reused"] = true;
            return result;
        }
    }
    if (drafts_.contains(name) || discardedDocuments_.contains(name))
        error(ErrorKind::Conflict, "Forge draft name is unavailable");
    if (std::ranges::count_if(drafts_, [](const auto& pair) { return !pair.second->delivered; }) >= MaxActiveDocuments)
        error(ErrorKind::Conflict, "Active draft limit reached. Commit or abandon a draft before opening another");

    std::vector<std::size_t> batches;
    if (editing) batches.push_back(input.at("commands").size());
    if (world) checkWorldClaims(std::get<WorldTarget>(target),name,independent);
    auto item = makeDraft(cache(),agent,input,assets_,batches);
    if (editing) {
        if (std::holds_alternative<animation::FrameTarget>(target))
            item->get<animation::FrameSession>().checkPublishedIds(parseRecipe(input, assets_));
        item->transactionAuthors.push_back(agent);
        ++item->revision;
        ++item->previewRevision;
    }
    item->documentId = documentIdentity(NativeProfile, sourceSnapshot_, item->target, name);
    item->shared = shared;
    item->independentWorld = independent;
    if (independent) item->documentId += "/" + name;
    item->documentLifecycle.open(document);
    auto result = item->summary();
    result["draft"] = name;
    result["reused"] = false;
    diag::Operation::draft(item->journal.at("target"), item->revision, item->previewRevision);
    candidate = std::move(item);
    return result;
}

namespace {
// Old journal entries use the original cache. An editor restore operates
// on the state at draft creation, including any prior project commits.
Json originalFields(const DefinitionSession& session, const cache::Cache& source, const Json& args) {
    const auto basis = args.value("basis","source");
    if (basis == "draft") return definitionFields(session.original());
    if (basis != "source") error(ErrorKind::Recipe,"Use basis=draft or basis=source");
    if (!session.target().id) error(ErrorKind::Target,"The definition has no source cache ID");
    return definitionFields(DefinitionSession(source,session.target()).draft());
}
}

Json Workspace::change(const std::string& agent, const Json& request, const CommandSequence* native,
                       const Json* replay) {
    const auto op = request.at("op").get<std::string>();
    if (op == "gameplay") {
        if (request.value("action","") == "take_over" && request.contains("assignee") &&
            !agents_.contains(identifier(request.at("assignee"))))
            error(ErrorKind::Target,"Unknown participant");
        return gameplay_.change(agent,localEditor_,options_.project,cache(),request,replay);
    }
    const auto name = identifier(request.at("draft"));
    if (op == "npc_model") return openNpcModel(agent,request);
    if (drafts_.contains(name) && drafts_.at(name)->delivered)
        error(ErrorKind::Conflict, "The delivered Forge draft is frozen");
    auto& item = draft(request);
    diag::Operation::draft(item.journal.at("target"), item.revision, item.previewRevision);
    const bool local = agent == localEditor_;
    const bool editing = op == "apply" || op == "reset_definition" || op == "undo" || op == "redo";
    item.authority.checkGeneration(request,local,op == "take_over");
    if (op != "take_over" && item.authority.owner != agent &&
        (!editing || (!local && (!item.shared && !item.authority.holdsRegion(agent)))))
        error(ErrorKind::Conflict,"Forge draft is owned by " + item.authority.owner);
    if (editing && !local && item.authority.displaced.contains(agent))
        error(ErrorKind::Conflict,"Authority was handed off. Stop writing this draft.");
    const auto expected = number(request.at("revision"), UINT64_MAX);
    if (expected != item.revision) {
        return {{"category","conflict"}, {"message","Forge draft revision changed"}, {"draft",name},
            {"expected_revision",expected}, {"actual_revision",item.revision}};
    }
    if (op == "take_over") {
        const auto destination = request.contains("assignee") ? identifier(request.at("assignee")) : agent;
        if (!agents_.contains(destination)) error(ErrorKind::Target,"Unknown participant");
        std::optional<std::uint16_t> region;
        if (request.contains("region")) region = number<std::uint16_t>(request.at("region"),65535);
        auto proposed = item.authority;
        auto notice = proposed.transfer(name,agent,destination,localEditor_,item.independentWorld ? "" : options_.worldBuilder,region);
        item.authority = std::move(proposed);
        ++item.revision;
        auto result = item.summary();
        result["handoff"] = std::move(notice);
        return result;
    }
    if (op == "save_document" || op == "discard_document" || op == "abandon_document") {
        const bool legacyWorld = std::holds_alternative<WorldTarget>(item.target) && !item.independentWorld;
        const bool releaseLegacy = legacyWorld && op == "abandon_document" && item.transactions.empty();
        if ((!item.assetDocument() && !releaseLegacy) || item.authority.owner!=agent)
            error(ErrorKind::Target,legacyWorld ? "Commit all legacy world edits before releasing its region claims"
                                               : "Document checkpoints require an owned asset draft");
        if ((item.independentWorld || releaseLegacy) && op != "save_document")
            item.authority.requireWholeDraft(agent);
        if (op=="save_document") {
            item.checkpointDocument();
            ++item.revision;
            return item.summary();
        }
        // Abandon is a separate, explicit owner-authorized operation. It
        // removes the complete uncommitted asset, including its checkpoint.
        const auto action = op == "abandon_document" ? DocumentDiscard::Remove
            : item.documentLifecycle.discard(item.documentCheckpoint.has_value());
        if (action==DocumentDiscard::Unmanaged)
            error(ErrorKind::Conflict,"Legacy live drafts cannot be discarded; save a checkpoint first");
        if (action==DocumentDiscard::CollaboratorConflict)
            error(ErrorKind::Conflict,"A collaborator changed this document since its checkpoint; save before closing");
        if (action==DocumentDiscard::Remove) {
            if (const auto* target = std::get_if<DefinitionTarget>(&item.target);
                target && target->family == DefinitionFamily::Npc && target->id) {
                const auto original = makeDraft(cache(),agent,recipe(item.journal.at("target")),assets_);
                checkNpcLinks(*original);
            }
            const auto revision=item.revision+1;
            discardedDocuments_.insert(name);
            if (world_ == name) world_.reset();
            drafts_.erase(name);
            return {{"revision",revision},{"removed",true}};
        }
        if (action==DocumentDiscard::Keep) return item.summary();
        const auto& saved=*item.documentCheckpoint;
        if (item.npcLink && !saved.transactions.empty()) checkNpcActivation(item,agent);
        auto replacement=makeDraft(cache(),item.authority.owner,saved.recipe,assets_,saved.transactions);
        replacement->transactionAuthors=saved.authors;
        replacement->shared=item.shared;
        replacement->historyPolicy=item.historyPolicy;
        replacement->revision=item.revision+1;
        replacement->previewRevision=item.previewRevision+1;
        replacement->inheritDocumentState(item);
        checkNpcLinks(*replacement);
        replacement->documentLifecycle.saved();
        if (replacement->independentWorld) {
            const auto& regions = std::get<WorldTarget>(replacement->target).regions;
            for (auto it = replacement->authority.reservations.begin(); it != replacement->authority.reservations.end();) {
                if (std::ranges::find(regions,std::stoi(it.key())) == regions.end()) it = replacement->authority.reservations.erase(it);
                else ++it;
            }
        }
        auto result=replacement->summary();
        drafts_.at(name).swap(replacement);
        return result;
    }
    if (op == "reservations" || op == "reserve_region") {
        if (agent != item.authority.owner) error(ErrorKind::Conflict, "Only the owner manages reservations");
        const auto* target = std::get_if<WorldTarget>(&item.target);
        if (!target) error(ErrorKind::Target, "Reservations require a world draft");
        // Ordinary assignments are editable by the world owner. A region
        // handed to another participant must first be returned by its holder.
        if (!recovering_ && item.authority.generation && !local) {
            if (op == "reservations") item.authority.requireWholeDraft(agent);
            else {
                const auto key = std::to_string(number<std::uint16_t>(request.at("region"),65535));
                if (item.authority.reservations.contains(key) && item.authority.reservations.at(key) != agent)
                    error(ErrorKind::Conflict,"The region controller must return this reservation");
            }
        }
        if (op == "reservations") {
            item.authority.reservationsEnabled = request.at("enabled").get<bool>();
        } else {
            const auto id = number<std::uint16_t>(request.at("region"), 65535);
            if (std::find(target->regions.begin(), target->regions.end(), id) == target->regions.end())
                error(ErrorKind::Target, "Region is outside the draft");
            const auto key = std::to_string(id);
            const auto& value = request.at("assignee");
            if (value.is_null()) item.authority.reservations.erase(key);
            else {
                const auto assignee = identifier(value);
                if (!agents_.contains(assignee)) error(ErrorKind::Target, "Unknown participant");
                if (item.authority.displaced.contains(assignee))
                    error(ErrorKind::Conflict,"Restore draft authority before assigning this participant a region");
                item.authority.reservations[key] = assignee;
            }
        }
        ++item.revision;
        return item.summary();
    }
    if (op == "expand_world") {
        if (agent != item.authority.owner)
            error(ErrorKind::Conflict,
                  "Only the owner can expand the world");

        if (!std::holds_alternative<WorldTarget>(item.target))
            error(ErrorKind::Target, "Expected a world draft");

        auto full = item.journal;
        auto& regions = full["target"]["regions"];
        const auto& additions = request.at("regions");

        if (!additions.is_array() || additions.empty())
            error(ErrorKind::Recipe, "Expected region IDs");

        for (const auto& value : additions) {
            const auto id = number<std::uint16_t>(value, 65535);
            if (std::find(regions.begin(), regions.end(), id)
                == regions.end())
                regions.push_back(id);
        }

        if (regions.size() > 16)
            error(ErrorKind::Target,
                  "World draft supports at most 16 regions");

        if (full == item.journal)
            return item.summary();

        const auto expanded = parseRecipe(recipe(full.at("target")),assets_).target;
        checkWorldClaims(std::get<WorldTarget>(expanded),name,item.independentWorld);
        auto active = item.activeRecipe();
        active["target"] = full["target"];

        const std::vector<std::size_t> batches(
            item.transactions.begin(),
            item.transactions.begin() + item.historyCursor);

        auto replacement = makeDraft(
            cache(), item.authority.owner, active, assets_, batches);

        replacement->journal = std::move(full);
        replacement->transactions = item.transactions;
        replacement->historyCursor = item.historyCursor;
        replacement->transactionAuthors = item.transactionAuthors;
        replacement->inheritDocumentState(item);
        replacement->historyPolicy = item.historyPolicy;
        replacement->shared = item.shared;
        replacement->focus = item.focus;
        replacement->revision = item.revision + 1;
        replacement->previewRevision = item.previewRevision + 1;

        replacement->markDocumentEdit(agent);
        auto result = replacement->summary();
        drafts_.at(name).swap(replacement);
        return result;
    }

    if (op == "history_policy") {
        if (agent != item.authority.owner)
            error(ErrorKind::Conflict,
                  "Only the draft owner can change history permissions");

        if (!std::holds_alternative<WorldTarget>(item.target) && !item.assetDocument())
            error(ErrorKind::Target,
                  "History policy requires a shared editable draft");

        const auto policy = request.at("policy").get<std::string>();

        if (policy != "personal" &&
            policy != "collaborative" &&
            policy != "owner_only")
            error(ErrorKind::Recipe, "Invalid history policy");

        item.historyPolicy = policy;
        ++item.revision;
        return item.summary();
    }

    if (item.npcLink) checkNpcActivation(item,agent);
    const bool scoped = item.authority.reservationsEnabled && !item.authority.reservations.empty();
    // Older journal receipts only considered native records. Reproduce those
    // decisions so recovery doesn't introduce new conflicts or handoffs.
    const bool legacyScope = recovering_ && (!replay || !replay->contains("affected_regions"));
    std::set<std::uint16_t> affected;
    const auto authorize = [&](DraftAuthority& proposed, const Draft* candidate) -> Json {
        if (legacyScope && localEditor_.empty()) return nullptr;
        if (scoped && candidate) {
            affected = affectedRegions(item.get<WorldInspection>().session(),
                                       candidate->get<WorldInspection>().session(),!legacyScope);
        }
        return proposed.authorizeEdit(name,agent,localEditor_,item.shared,affected);
    };

    if (op == "undo" || op == "redo") {
        if (!std::holds_alternative<WorldTarget>(item.target) && !item.assetDocument())
            error(ErrorKind::Target,
                  "History requires an editable draft");

        auto cursor = item.historyCursor;

        if (op == "undo") {
            if (cursor == 0)
                error(ErrorKind::Operation, "Nothing to undo");
            --cursor;
        } else {
            if (cursor == item.transactions.size())
                error(ErrorKind::Operation, "Nothing to redo");
            ++cursor;
        }

        if (!recovering_ && !local &&
            item.historyPolicy == "owner_only" &&
            agent != item.authority.owner)
            error(ErrorKind::Conflict,
                  "History is restricted to the draft owner");

        const auto transactionIndex =
            op == "undo" ? cursor : cursor - 1;

        if (!recovering_ &&
            item.historyPolicy == "personal" &&
            item.transactionAuthors.at(transactionIndex) != agent)
            error(ErrorKind::Conflict,
                  "Transaction belongs to another participant");

        auto active = item.journal;
        std::vector<std::size_t> batches(
            item.transactions.begin(),
            item.transactions.begin() + cursor);

        std::size_t count = 0;
        for (const auto size : batches) count += size;

        auto& commands = active.at("commands");
        while (commands.size() > count)
            commands.erase(commands.size() - 1);

        auto replacement = makeDraft(
            cache(), item.authority.owner, active, assets_, batches);

        replacement->journal = item.journal;
        replacement->transactions = item.transactions;
        replacement->historyCursor = cursor;
        replacement->transactionAuthors = item.transactionAuthors;
        replacement->inheritDocumentState(item);
        replacement->historyPolicy = item.historyPolicy;
        replacement->shared = item.shared;
        replacement->revision = item.revision + 1;
        replacement->previewRevision = item.previewRevision + 1;
        replacement->focus = nullptr;
        checkNpcLinks(*replacement);
        auto notice = authorize(replacement->authority,replacement.get());
        replacement->markDocumentEdit(agent);

        auto result = replacement->summary();
        if (!notice.is_null()) result["handoff"] = std::move(notice);
        if (scoped) result["affected_regions"] = affected;
        drafts_.at(name).swap(replacement);
        return result;
    }

    if (op != "apply" && op != "reset_definition") error(ErrorKind::Recipe, "Unknown Forge draft operation");
    Json commands;
    if (op == "reset_definition") {
        if (!std::holds_alternative<DefinitionTarget>(item.target))
            error(ErrorKind::Target, "Reset requires a definition draft");
        auto fields = originalFields(item.get<DefinitionSession>(),source_,request);
        if (fields.empty()) error(ErrorKind::Target, "This definition has no editable fields");
        if (request.contains("fields")) {
            const auto& selected = request.at("fields");
            if (!selected.is_array() || selected.empty())
                error(ErrorKind::Recipe, "Expected nonempty reset field names");
            auto subset = Json::object();
            for (const auto& field : selected) {
                if (!field.is_string()) error(ErrorKind::Recipe, "Expected a definition field name");
                const auto key = field.get<std::string>();
                if (subset.contains(key)) error(ErrorKind::Recipe, "Duplicate definition field: " + key);
                if (!fields.contains(key)) error(ErrorKind::Recipe, "Unknown definition field: " + key);
                subset[key] = fields.at(key);
            }
            fields = std::move(subset);
        }
        commands = Json::array({Json{{"type", "definition.set"}, {"fields", std::move(fields)}}});
    } else {
        commands = request.at("commands");
    }
    if (!commands.is_array() || commands.empty() || commands.size() > 128 ||
        item.activeCommandCount() + commands.size() > MaxCommands) {
        error(ErrorKind::Recipe, "Expected 1–128 commands and at most 4096 commands in a draft");
    }
    const auto start = Clock::now();
    // A staged model or image already has a checked target and none of
    // its commands reads a file. Preserve the usual guards for other recipes.
    const auto& subject = item.journal.at("target");
    if (!subject.contains("input") && !subject.contains("source_native"))
        requireSelfContained(recipe(subject,commands));
    std::optional<CommandSequence> decoded;
    if (native) {
        const auto* expected = std::get_if<WorldTarget>(&item.target);
        const auto* supplied = std::get_if<WorldTarget>(&native->target);
        if (!expected || !supplied || *expected != *supplied)
            error(ErrorKind::Target, "Native command target differs from draft");
    } else {
        decoded.emplace(parseBatch(item.target,item.journal.at("target"),commands,assets_));
    }
    const auto& sequence = native ? *native : *decoded;
    // Some old journals removed and recreated a published frame in separate transactions.
    if (!replay && std::holds_alternative<animation::FrameTarget>(item.target))
        item.get<animation::FrameSession>().checkPublishedIds(sequence);

    const auto parsed = Clock::now();
    auto journal = item.activeRecipe();
    for (const auto& command : commands) journal["commands"].push_back(command);
    auto focus = item.focus;
    for (const auto& command : commands) {
        if (command.contains("area") && command["area"].is_object()) {
            focus = command["area"];
            focus["plane"] = focus.value("plane",0);
        }
        if (command.contains("position") && command["position"].is_object()) focus = command["position"];
        if (command.contains("anchor") && command["anchor"].is_array() && command["anchor"].size() == 3) {
            const auto& anchor = command["anchor"];
            focus = {{"x",anchor.at(0)},{"y",anchor.at(1)},{"plane",anchor.at(2)}};
        }
        if (focus.is_object() && command.contains("plane")) focus["plane"] = command["plane"];
    }
    item.transactions.reserve(item.transactions.size() + 1);
    auto authors = item.transactionAuthors;
    authors.resize(item.historyCursor);
    authors.push_back(agent);

    // Keep the fast in-place path for ordinary drafts. For a partitioned
    // world, execute on a candidate and compare native records. This covers
    // mixed commands, placements and seams as well as individual strokes.
    auto proposed = item.authority;
    std::unique_ptr<Draft> candidate;
    const auto* definition = std::get_if<DefinitionTarget>(&item.target);
    const bool hasLinks = definition && definition->family == DefinitionFamily::Npc && definition->id &&
        std::ranges::any_of(drafts_,[&](const auto& entry) {
            const auto& model = entry.second;
            return !model->delivered && model->npcLink && model->npcLink->npc == *definition->id;
        });
    if (scoped || hasLinks) {
        const std::vector<std::size_t> active(item.transactions.begin(),
            item.transactions.begin()+item.historyCursor);
        candidate = makeDraft(cache(),item.authority.owner,item.activeRecipe(),assets_,active);
    }
    Json notice;
    if (!candidate) notice = authorize(proposed,nullptr);
    const auto changed = candidate ? candidate->execute(sequence) : item.execute(sequence);
    if (candidate) {
        checkNpcLinks(*candidate);
        notice = authorize(proposed,candidate.get());
        item.session.swap(candidate->session);
        item.capture.swap(candidate->capture);
        item.captureNeedsRefresh = scoped;
    }
    item.authority = std::move(proposed);
    item.transactionAuthors.swap(authors);
    const auto executed = Clock::now();
    item.transactions.resize(item.historyCursor);
    item.transactions.push_back(commands.size());
    item.historyCursor = item.transactions.size();
    item.journal.swap(journal);
    item.focus.swap(focus);
    item.markDocumentEdit(agent);
    ++item.revision;
    if (item.capture) item.capture->invalidate(changed);
    if (!item.capture || !changed.empty()) ++item.previewRevision;
    auto result = item.summary();
    if (!notice.is_null()) result["handoff"] = std::move(notice);
    if (scoped) result["affected_regions"] = affected;
    result["changed_regions"] = changed;
    result["recipe_and_references_us"] = std::chrono::duration_cast<std::chrono::microseconds>(parsed - start).count();
    result["execute_us"] = std::chrono::duration_cast<std::chrono::microseconds>(executed - parsed).count();
    return result;
}

void Workspace::checkWorldClaims(const WorldTarget& target, const std::string& name, bool independent) const {
    for (const auto& [other,item] : drafts_) {
        if (other == name || item->delivered) continue;
        // Preserve accepted pre-document journals. New writes may never
        // extend into an existing claim, including a legacy one.
        if (recovering_ && !independent && !item->independentWorld) continue;
        const auto* world = std::get_if<WorldTarget>(&item->target);
        if (!world) continue;
        for (const auto region : target.regions) {
            if (std::ranges::find(world->regions,region) != world->regions.end())
                error(ErrorKind::Conflict,"Region " + std::to_string(region) + " already belongs to map document " + other);
        }
    }
}

std::optional<Workspace::WorldRevision> Workspace::worldRevision(std::uint16_t region) const {
    if (journalFailed_) throw std::runtime_error("Forge journal requires recovery");
    std::optional<WorldRevision> found;
    for (const auto& [name,item] : drafts_) {
        if (item->delivered) continue;
        const auto* world = std::get_if<WorldTarget>(&item->target);
        if (!world || std::ranges::find(world->regions,region) == world->regions.end()) continue;
        if (found) error(ErrorKind::Conflict,"Multiple world drafts claim region " + std::to_string(region));
        found = WorldRevision{name,item->revision,item->previewRevision,item->shared};
    }
    return found;
}

std::optional<Workspace::WorldRevision>
Workspace::worldRevision() const {
    if (journalFailed_)
        throw std::runtime_error("Forge journal requires recovery");

    if (!world_) return std::nullopt;

    const auto& item = *drafts_.at(*world_);
    return WorldRevision{
        *world_, item.revision,
        item.previewRevision, item.shared
    };
}

std::string Workspace::localEditorSession() {
    if (journalFailed_)
        throw std::runtime_error("Forge journal requires recovery");

    // A user name supplied to join never confers local editor privileges.
    // Persist a separate token and role, including on older agent-only journals.
    if (localEditor_.empty()) {
        std::string name = "elforge-operator";
        for (unsigned suffix = 1; agents_.contains(name) || name == options_.worldBuilder; ++suffix)
            name = "elforge-operator-" + std::to_string(suffix);
        const auto key = token();
        save({{"version",2},{"action","join"},{"agent",name},{"token",key},{"local_editor",true}});
        localEditor_ = name;
        agents_.emplace(name,Agent{key,Clock::now()});
        ++change_;
    }
    auto& participant = agents_.at(localEditor_);
    participant.seen = Clock::now();
    return participant.token;
}

Json Workspace::run(const Json& input) {
    return dispatch(input, nullptr);
}

Json Workspace::applyWorld(const std::string& session, const std::string& name,
    std::uint64_t revision, const std::string& id, const CommandSequence& sequence) {
    if (!std::holds_alternative<WorldTarget>(sequence.target))
        error(ErrorKind::Target, "Expected native world commands");
    // Keep the native fast path limited to commands whose typed representation
    // has no external file references or symbolic asset substitutions.
    bool fastPath = true;
    for (const auto& command : sequence.commands) {
        const auto* world = std::get_if<WorldCommand>(&command);
        if (!world)
            error(ErrorKind::Recipe, "Expected a world command");

        if (!std::holds_alternative<SculptTerrain>(*world))
            fastPath = false;
    }

    auto encoded = Json::parse(CommandWriter{}.write(sequence));
    return dispatch({{"op","apply"},{"session",session},{"draft",name},
        {"revision",revision},{"id",id},{"commands",std::move(encoded.at("commands"))}},
        fastPath ? &sequence : nullptr);
}


Json Workspace::applyDefinition(
    const std::string& session,
    const std::string& name,
    std::uint64_t revision,
    const std::string& transaction,
    const CommandSequence& sequence) {

    const auto* supplied =
        std::get_if<DefinitionTarget>(&sequence.target);

    if (!supplied)
        error(ErrorKind::Target,
              "Expected native definition commands");

    const auto& item = draft(Json{{"draft", name}});

    const auto* expected =
        std::get_if<DefinitionTarget>(&item.target);

    if (!expected || *expected != *supplied)
        error(ErrorKind::Target,
              "Definition command target differs from draft");

    if (sequence.commands.empty())
        error(ErrorKind::Recipe,
              "Empty definition transaction");

    for (const auto& command : sequence.commands) {
        if (!std::holds_alternative<DefinitionCommand>(
                command))
            error(ErrorKind::Recipe,
                  "Expected definition command");
    }

    auto encoded =
        Json::parse(CommandWriter{}.write(sequence));

    return dispatch({
        {"op", "apply"},
        {"session", session},
        {"draft", name},
        {"revision", revision},
        {"id", transaction},
        {"commands", std::move(encoded.at("commands"))}
    }, nullptr);
}

const WorldInspection& Workspace::worldInspection(const std::string& name) const {
    const auto& item = draft(Json{{"draft",name}});
    if (!std::holds_alternative<WorldTarget>(item.target))
        error(ErrorKind::Target, "Expected a world draft");
    return *std::get<std::unique_ptr<WorldInspection>>(item.session);
}

Json Workspace::dispatch(const Json& input, const CommandSequence* native) {
    if (journalFailed_) throw std::runtime_error("Forge journal failed; restart the service to recover durable state");
    const auto op = input.at("op").get<std::string>();
    if (op == "status") {
        if (input.contains("session") && !input["session"].is_null()) authenticate(input);
        if (input.value("compact", false) || input.contains("draft")) return compactStatus(status(), input);
        return status();
    }
    if (op == "join") {
        const auto name = identifier(input.at("agent"));
        if (agents_.size() >= 64 || agents_.contains(name)) {
            error(ErrorKind::Conflict, "Agent name is already reserved; reconnect with its session token");
        }
        const auto key = token();
        save({{"version",2},{"action","join"},{"agent",name},{"token",key}});
        agents_.emplace(name, Agent{key, Clock::now(), {}, diag::Operation::enabled()});
        diag::Operation::agent(name);
        diag::Operation::connect(name, "connected");
        ++change_;
        return {{"ok",true},{"agent",name},{"session",key},{"world_builder",name == options_.worldBuilder}};
    }
    if (op == "inspect" && !input.contains("session") && input.value("query", "summary") == "summary")
        return inspect(input);
    const auto agent = authenticate(input);
    if (op == "request_handoff") {
        const auto name = identifier(input.at("draft"));
        const auto found = drafts_.find(name);
        if (found == drafts_.end() || found->second->delivered)
            return {{"ok",false},{"category","target"},{"message","Draft is no longer active"}};
        const auto& doc = *found->second;
        if (doc.authority.owner == agent)
            return {{"ok",false},{"category","conflict"},{"message","You already own this draft"}};
        if (doc.revision != number(input.at("revision"),UINT64_MAX) || doc.authority.generation != number(input.at("generation"),UINT64_MAX))
            return {{"ok",false},{"category","conflict"},{"message","Refresh the draft revision and generation before requesting control"}};
        Json request{{"draft",name},{"requester",agent},{"owner",doc.authority.owner},
                     {"revision",doc.revision},{"generation",doc.authority.generation}};
        handoffRequests_.insert_or_assign(agent,request);
        return {{"ok",true},{"request",std::move(request)}};
    }
    if (op == "leave") {
        agents_.at(agent).seen.reset();
        agents_.at(agent).diagnosedConnected = false;
        diag::Operation::connect(agent, "disconnected");
        return {{"ok",true}};
    }
    if (op == "annotate") {
        const auto fields = diag::annotationFields(input.at("annotation"));
        diag::Operation::annotation(fields);
        return {{"ok",true},{"recorded",diag::Operation::enabled()}};
    }
    if (op == "export") {
        const auto& item = draft(input);
        diag::Operation::draft(item.journal.at("target"), item.revision, item.previewRevision);
        const bool symbolic = input.value("symbolic", false);
        const auto active = item.activeRecipe();
        const auto output = symbolic ? active :
            Json::parse(CommandWriter{}.write(parseRecipe(item.delivered ? item.sealedRecipe : active, assets_)));
        return {{"ok",true},{"recipe",output},{"revision",item.revision}};
    }
    if (op == "export-plan") {
        if (agent != options_.worldBuilder && agent != localEditor_) error(ErrorKind::Conflict, "Only the coordinator or editor can export the publication plan");
        return {{"ok",true},{"plan",committedPlan(history_.steps)},{"commit_revision",history_.entries.size()},{"source_snapshot",sourceSnapshot_}};
    }
    if (op == "gameplay" && input.value("action","") == "profiles") return gameplay_.profiles(options_.project,input);
    if (op == "gameplay" && input.value("action","") == "inspect") return gameplay_.inspect(input);
    if (op == "preview_set") {
        try {
            // One candidate per author. At most four full native copies are
            // pinned across the host, separate from existing play snapshots.
            const auto existing = std::ranges::find_if(previews_,[&](const auto& p){return p.second->owner == agent;});
            if (existing == previews_.end() && previews_.size() >= 4)
                error(ErrorKind::Conflict,"Four active linked scenes. Close an unused preview first.");
            std::uint64_t id = 0;
            do {
                if (RAND_bytes(reinterpret_cast<unsigned char*>(&id), sizeof(id)) != 1)
                    throw std::runtime_error("Cannot allocate a preview handle");
                id &= (std::uint64_t{1} << 52) - 1;
            } while (!id || previews_.contains(id));
            auto scene = buildScene(id,agent,input.at("members"),number(input.at("commit_revision"),UINT64_MAX));
            auto receipt = scene->receipt;
            previews_.emplace(id,std::move(scene));
            if (existing != previews_.end()) previews_.erase(existing);
            return receipt;
        } catch (const ForgeError& issue) {
            return {{"ok",false},{"category",category(issue.kind())},{"message",issue.what()}};
        }
    }
    if (op == "preview_clear") {
        const auto id = number(input.at("preview_id"),UINT64_MAX);
        const auto it = previews_.find(id);
        if (it == previews_.end() || (it->second->owner != agent && agent != localEditor_))
            error(ErrorKind::Conflict,"Unknown or unavailable preview");
        previews_.erase(it);
        return {{"ok",true},{"cleared",id}};
    }
    if (op == "project") {
        if (input.at("query") == "preview")
            return linkedScene(number(input.at("arguments").at("preview_id"),UINT64_MAX),agent).receipt;
        return inspectProject(input,agent);
    }
    if (op == "inspect") return inspect(input);
    if (op == "asset" && input.at("action") == "export") return exportAsset(input.at("arguments"));
    if (op != "gameplay" && op != "asset" && op != "npc_model" && op != "take_over" && op != "commit_set" && op != "compensate" && op != "prepare_release" && op != "open" && op != "apply" && op != "reset_definition" && op != "deliver" && op != "save_document" && op != "discard_document" && op != "abandon_document" && op != "undo" && op != "redo" && op != "history_policy" && op != "expand_world" && op != "reservations" && op != "reserve_region") error(ErrorKind::Recipe, "Unknown live Forge operation");
    auto request = input;
    request.erase("session");
    request.erase("client");
    const auto id = identifier(request.at("id"));
    const auto key = std::pair{agent, id};
    if (const auto item = accepted_.find(key); item != accepted_.end()) {
        if (item->second.request != request) error(ErrorKind::Conflict, "Request ID was used for a different command");
        diag::Operation::retry();
        return item->second.result;
    }
    const auto started = Clock::now();
    Json result;
    std::unique_ptr<Candidate> next;
    std::unique_ptr<Draft> asset;
    std::optional<Descriptor> reviewLock;
    try {
        if (op == "commit_set" || op == "compensate" || op == "prepare_release") {
            for (const auto& [field, value] : request.items()) {
                if (field != "op" && field != "id" && field != "commit_revision" &&
                    !(op == "commit_set" && field == "members"))
                    error(ErrorKind::Recipe,"Unknown project argument " + field);
            }
        }
        if (isProjectCommit(op)) {
            next = stageCommit(agent,request);
            result = next->receipt;
            reviewLock.emplace(invalidateRelease(options_.project,options_.cache));
        } else if (op == "asset") {
            result = prepareAsset(agent,request,asset);
        } else if (op == "open") {
            result = prepareOpen(agent,request,asset);
        } else if (op == "prepare_release") {
            result = prepareRelease(request);
        } else {
            result = change(agent,request,native);
        }
    } catch (const ForgeError& issue) {
        result = {{"category",category(issue.kind())},{"message",issue.what()}};
    } catch (const Json::exception& issue) {
        result = {{"category","recipe"},{"message",issue.what()}};
    } catch (const std::exception& issue) {
        result = {{"category","operation"},{"message",issue.what()}};
    }
    const bool success = !result.contains("category");
    result["ok"] = success;
    result["request_id"] = id;
    result["agent"] = agent;
    result["duration_us"] = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - started).count();
    // Preparing an external review is repeatable and carries no write authority.
    if (op == "prepare_release") return result;
    // A rejected payload has no effect to replay. Keep untrusted input bytes
    // and rejected path arguments out of the durable journal.
    if (!success && (isProjectCommit(op) || op == "asset" || op == "open" || op == "apply")) return result;
    save({{"version",2},{"action","change"},{"agent",agent},{"request",request},{"result",result}});
    if (success) {
        if (next) install(*next);
        if (asset) installAsset(result,std::move(asset));
        noteChange(agent, request, result);
        accepted_.emplace(key, Record{std::move(request), result});
    }
    return result;
}

AnimationSource Workspace::animationSource(const Draft& item, const Json& arguments) const {
    if (arguments.contains("revision") && number(arguments.at("revision"),UINT64_MAX) != item.revision)
        error(ErrorKind::Conflict,"Draft changed before animation capture");
    const auto* frames = std::get_if<animation::FrameTarget>(&item.target);
    const auto* definition = std::get_if<DefinitionTarget>(&item.target);
    const auto* sequence = definition && definition->family == DefinitionFamily::Sequence
        ? &std::get<eld::sequence::SequenceDefinition>(item.get<DefinitionSession>().draft()) : nullptr;
    if (!frames && !sequence)
        error(ErrorKind::Target, "Choose a native frame set or sequence. For a model clip, use "
            "animation_clip with capture or compile-animation with a compatible binding model.");
    if (arguments.contains("project_revision") &&
        number(arguments.at("project_revision"),UINT64_MAX) != projectRevision_)
        error(ErrorKind::Conflict,"Project changed before animation inspection");
    const auto* draftFrames = frames ? &item.get<animation::FrameSession>().draft() : nullptr;
    if (arguments.contains("frame_draft") || arguments.contains("frame_revision")) {
        if (!sequence || !arguments.contains("frame_draft") || !arguments.contains("frame_revision"))
            error(ErrorKind::Recipe,"A sequence preview requires frame_draft and frame_revision together");
        if (item.delivered)
            error(ErrorKind::Conflict,"Open a working sequence to preview a different frame draft");
        const auto& overlay = draft({{"draft",arguments.at("frame_draft")}});
        if (number(arguments.at("frame_revision"),UINT64_MAX) != overlay.revision)
            error(ErrorKind::Conflict,"Frame draft changed before sequence preview");
        if (overlay.delivered || !std::holds_alternative<animation::FrameTarget>(overlay.target))
            error(ErrorKind::Target,"Select an open native frame set as the sequence preview source");
        draftFrames = &overlay.get<animation::FrameSession>().draft();
    }
    // Sealed sequences retain the exact dependencies preceding the publication step.
    if (item.delivered)
        return {item.historicalBase ? item.historicalBase->cache : source_,sequence,draftFrames};
    // Like ElForge, resolve existing edited native IDs in the working view.
    // The workspace pins this cache until the next change under the same lock.
    return {*projectView().cache,sequence,draftFrames};
}

Json Workspace::inspect(const Json& request) {
    auto& item = draft(request);
    diag::Operation::draft(item.journal.at("target"), item.revision, item.previewRevision);
    const auto query = request.value("query", "summary");
    auto arguments = request.value("arguments", Json::object());
    const WorldInspection* linked = nullptr;
    const LinkedScene* preview = nullptr;
    if (arguments.contains("preview_id")) {
        if (query != "tile" && query != "path" && query != "placements" && query != "regions" &&
            query != "audit" && query != "validate" && query != "contour")
            error(ErrorKind::Recipe,"Linked inspection requires a map query");
        const auto name = request.at("draft").get<std::string>();
        auto& scene = linkedScene(number(arguments.at("preview_id"),UINT64_MAX),authenticate(request),name);
        preview = &scene;
        linked = scene.worlds.at(name).get();
        arguments.erase("preview_id");
    }
    if (arguments.contains("revision")) {
        if (number(arguments.at("revision"),UINT64_MAX) != item.revision)
            error(ErrorKind::Conflict,"Draft changed before inspection. Refresh the revision and selection.");
        arguments.erase("revision");
    }
    if (item.delivered && arguments.empty() &&
        (query == "model_native" || query == "image_native" || query == "palette" || query == "validate"))
        arguments = item.sealedOptions;
    Json result;
    if (query == "summary") {
        result = item.summary();
        if (std::holds_alternative<ModelTarget>(item.target)) {
            const auto& doc = item.get<ModelSession>().draft().document;
            result["meshes"] = doc.meshes.size();
            result["materials"] = doc.materials.size();
        } else if (std::holds_alternative<ImageTarget>(item.target)) {
            const auto& pixels = item.get<ImageSession>().draft();
            result["width"] = pixels.width;
            result["height"] = pixels.height;
            result["active_frame"] = item.get<ImageSession>().activeFrame();
            result["frame_count"] = item.get<ImageSession>().previewFrameCount();
        } else if (std::holds_alternative<DefinitionTarget>(item.target)) {
            const auto& session = item.get<DefinitionSession>();
            result["fields"] = Json::parse(session.inspect());
            result["modified"] = session.modified();
        } else if (std::holds_alternative<animation::FrameTarget>(item.target)) {
            if (item.assignedFrames) result["assigned_file_id"] = item.assignedFrames->fileId;
            auto ids = Json::array();
            for (const auto& frame : item.get<animation::FrameSession>().draft().frames) ids.push_back(frame.id);
            result["frame_ids"] = std::move(ids);
            const auto& frames = item.get<animation::FrameSession>().draft();
            result["slots"] = Json::array();
            for (const auto& slot : frames.skeleton.slots)
                result["slots"].push_back({{"type",static_cast<unsigned>(slot.type)},{"groups",slot.groups}});
            result["frames"] = Json::array();
            for (const auto& frame : frames.frames) {
                auto transforms = Json::array();
                for (const auto& transform : frame.transforms)
                    transforms.push_back({{"slot",transform.slot},{"components",{transform.x,transform.y,transform.z}}});
                result["frames"].push_back({{"id",frame.id},{"delay",frame.delay},{"transforms",std::move(transforms)}});
            }
        } else {
            result["regions"] = item.get<WorldInspection>().regions();
            result["built_regions"] = item.capture->builtRegions();
        }
    } else if (query == "clip_native") {
        if (!std::holds_alternative<ModelTarget>(item.target))
            error(ErrorKind::Target,"Choose a model clip, or use frame_native for a native frame set");
        result = inspectClip(item.get<ModelSession>(),arguments);
    } else if (query == "animation") {
        result = inspectAnimation(animationSource(item,arguments),arguments);
        result["historical"] = item.delivered;
        result["project_revision"] = projectRevision_;
    } else if (query == "geometry") {
        if (!std::holds_alternative<ModelTarget>(item.target))
            error(ErrorKind::Target,"Geometry inspection requires a model draft");
        result = inspectGeometry(item.get<ModelSession>().draft(),arguments);
    } else if (query == "pixels" || query == "palette") {
        if (!std::holds_alternative<ImageTarget>(item.target))
            error(ErrorKind::Target,"Pixel and palette inspection require an image draft");
        const auto& image = item.get<ImageSession>();
        result = query == "pixels" ? inspectPixels(image,arguments) : inspectPalette(image,arguments);
    } else if (query == "model_native") {
        if (!std::holds_alternative<ModelTarget>(item.target))
            error(ErrorKind::Target,"Native model encoding requires a model draft");
        result = modelNative(item.get<ModelSession>(),arguments);
        result["revision"] = item.revision;
        result["preview_revision"] = item.previewRevision;
    } else if (query == "image_native") {
        if (!std::holds_alternative<ImageTarget>(item.target))
            error(ErrorKind::Target,"Native image encoding requires an image draft");
        const auto compilation=item.get<ImageSession>().compile(readImageOptions(arguments));
        const auto payloads=assets::image::IndexedImageEncoder{}.encode(compilation.image);
        result={{"data",payloads.data},{"index",payloads.index},{"relocatable",true},
            {"revision",item.revision},{"preview_revision",item.previewRevision}};
    } else if (query == "frame_native") {
        if (std::holds_alternative<ModelTarget>(item.target))
            error(ErrorKind::Target,"A model clip is separate from a native frame set. Use compile-animation "
                "with a binding model for stepped translation clips, or keep the skeletal clip on the model.");
        if (!std::holds_alternative<animation::FrameTarget>(item.target))
            error(ErrorKind::Target,"Native frame encoding requires a frame-set draft");
        result={{"bytes",assets::animation::FrameEncoder{}.encode(item.get<animation::FrameSession>().draft())},
            {"revision",item.revision},{"preview_revision",item.previewRevision}};
    } else if (query == "definition_native") {
        if (!std::holds_alternative<DefinitionTarget>(item.target))
            error(ErrorKind::Target, "Native definition encoding requires a definition draft");
        const auto& session = item.get<DefinitionSession>();
        result = {{"bytes", session.nativeEncoding()}, {"modified", session.modified()},
                  {"revision", item.revision}, {"preview_revision", item.previewRevision}};
    } else if (query == "definition_original") {
        if (!std::holds_alternative<DefinitionTarget>(item.target))
            error(ErrorKind::Target, "Original requires a definition draft");
        const auto baseline = originalFields(item.get<DefinitionSession>(),source_,arguments);
        const auto current = definitionFields(item.get<DefinitionSession>().draft());
        result = {{"original", baseline}, {"current", current},
                  {"modified", baseline != current}, {"diff", Json::diff(baseline, current)}};
    } else if (query == "validate") {
        const diag::Scope profile(diag::Stage::Validation);
        if (std::holds_alternative<ModelTarget>(item.target)) result = validation(item.get<ModelSession>().validate(readModelOptions(arguments)));
        else if (std::holds_alternative<ImageTarget>(item.target)) {
            result=validation(item.get<ImageSession>().validate(readImageOptions(arguments)));
        }
        else if (std::holds_alternative<DefinitionTarget>(item.target)) result = validation(item.get<DefinitionSession>().validate());
        else if (std::holds_alternative<WorldTarget>(item.target)) result = validation((linked ? *linked : item.get<WorldInspection>()).session().validate());
        else {
            const auto& frames = item.get<animation::FrameSession>().draft();
            const auto bytes = assets::animation::FrameEncoder{}.encode(frames);
            result = {{"valid",true},{"native_bytes",bytes.size()}};
        }
    } else if (std::holds_alternative<WorldTarget>(item.target)) {
        const auto& world = linked ? *linked : item.get<WorldInspection>();
        if (query == "audit") {
            const auto view = preview ? preview->view : projectView();
            result = auditScene(world,*view.cache,arguments);
        } else if (query == "tile") {
            result = world.tile(tilePosition(arguments), {.5f,.5f});
        } else if (query == "regions") {
            result = world.regions(arguments.value("group",""));
        } else if (query == "path") {
            const auto first = tilePosition(arguments.at("from"));
            const auto last = tilePosition(arguments.at("to"));
            result = world.path({first.x, first.y, first.sourcePlane}, {last.x, last.y, last.sourcePlane});
        } else if (query == "contour") {
            result = world.contour(arguments);
        } else if (query == "placements") {
            const auto p = tilePosition(arguments);
            const WorldArea area{p.x,p.y,number(arguments.at("width"),16384),number(arguments.at("height"),16384),p.sourcePlane};
            result = world.placements(area, number(arguments.value("limit",Json(100u)),250u),
                number(arguments.value("offset",Json(0u)),UINT32_MAX),
                worldFilter<PlacementId>(arguments,"placement"),worldFilter<PlacementGroupId>(arguments,"group"));
        } else error(ErrorKind::Recipe, "Unknown live world query: " + query);
    } else error(ErrorKind::Recipe, "Unknown live draft query: " + query);
    return {{"ok",true},{"revision",item.revision},{"result",std::move(result)}};
}

void Workspace::observeCapture(const Json& request) const noexcept {
    try {
        if (request.contains("session") && request["session"].is_string()) {
            const auto& token = request["session"].get_ref<const std::string&>();
            for (const auto& [name, agent] : agents_) {
                if (agent.token == token) {
                    diag::Operation::agent(name);
                    break;
                }
            }
        }
        const auto& item = draft(request);
        diag::Operation::draft(item.journal.at("target"), item.revision, item.previewRevision);
    } catch (...) {}
}

std::optional<std::pair<graphics::RgbaImage, std::uint64_t>> Workspace::imageCapture(const Json& request) {
    auto& item = draft(request);
    if (!std::holds_alternative<ImageTarget>(item.target)) return std::nullopt;
    if (request.contains("capture") && request.at("capture").contains("native_animation"))
        error(ErrorKind::Target,"Native animation capture requires a frame set or sequence");
    return std::pair{item.get<ImageSession>().draft(), item.revision};
}

std::pair<CaptureScene, CaptureRequest> Workspace::prepareCapture(const Json& request) {
    auto& item = draft(request);
    auto spec = request.value("capture", Json::object());
    LinkedScene* linked = nullptr;
    const auto mapName = request.at("draft").get<std::string>();
    if (spec.contains("preview_id")) {
        if (spec.contains("native_animation")) error(ErrorKind::Recipe,"Expected a map preview");
        linked = &linkedScene(number(spec.at("preview_id"),UINT64_MAX),authenticate(request),mapName);
        spec.erase("preview_id");
    }
    std::optional<Json> native;
    if (spec.contains("native_animation")) {
        if (spec.contains("animation_clip") || spec.contains("animation_time_ms") || spec.contains("model_preview"))
            error(ErrorKind::Recipe,"Choose either native_animation or a model clip preview");
        native = std::move(spec.at("native_animation"));
        spec.erase("native_animation");
    }
    auto options = parseCaptureRequest(spec);
    if (options.depth || options.normals || options.identification || options.wireframe ||
        spec.contains("focus_placement") || spec.contains("focus_group") || spec.contains("model_compile")) {
        error(ErrorKind::Recipe, "Use standalone Forge capture for diagnostic bundles, placement or group focus, or model compile options");
    }
    const auto revision = std::to_string(item.revision);
    CaptureScene scene;
    if (native) {
        scene = captureAnimation(animationSource(item,*native),*native,revision);
    } else if (const auto* world = std::get_if<WorldTarget>(&item.target)) {
        if (world->regions.empty() && !spec.contains("region")) {
            error(ErrorKind::Target, "World capture needs a centre region");
        }
        const auto region = spec.contains("region") ? number<std::uint16_t>(spec.at("region"), 65535) : world->regions.front();
        const auto plane = spec.contains("plane") ? number(spec.at("plane"), 3) : 0;
        if (!linked && (item.captureNeedsRefresh || (!item.captureCache && projectRevision_ != 0))) {
            const auto view = projectView();
            // Locations are bound when a world is loaded. A changed definition
            // therefore needs a fresh read of the resolved native regions, while
            // ordinary brush edits retain the incremental capture's region cache.
            std::unique_ptr<WorldInspection> resolved;
            const auto needsDefinitions = std::ranges::any_of(drafts_, [](const auto& entry) {
                const auto& doc = *entry.second;
                const auto* target = std::get_if<DefinitionTarget>(&doc.target);
                return target && target->id && !doc.delivered && doc.historyCursor &&
                    (target->family == DefinitionFamily::Location || target->family == DefinitionFamily::Floor);
            });
            if (needsDefinitions && view.diagnostics.empty())
                resolved = std::make_unique<WorldInspection>(*view.cache, CommandSequence{item.target, {}});
            item.capture = std::make_unique<WorldCapture>(*view.cache, resolved ? *resolved : item.get<WorldInspection>());
            item.resolvedWorld = std::move(resolved);
            item.captureCache = view.cache;
            item.captureNeedsRefresh = false;
        }
        scene = linked ? linked->captures.at(mapName)->scene(region,plane,linked->receipt.at("candidate_snapshot").get<std::string>())
                       : item.capture->scene(region, plane, revision);
        if (spec.contains("focus_tile")) {
            if (options.focus || options.view == CaptureView::Explicit) {
                error(ErrorKind::Recipe, "A tile focus requires one preset capture camera target");
            }
            auto tile = spec.at("focus_tile");
            tile["plane"] = tile.at("source_plane");
            const auto focus = tilePosition(tile);
            const auto sample = (linked ? *linked->worlds.at(mapName) : item.get<WorldInspection>()).tile(focus, {.5f,.5f});
            options.focus = math::Vec3{focus.x+.5f-scene.origin->x, sample.at("world_elevation").get<float>(),
                                       scene.origin->y-focus.y-.5f};
            if (!options.distance) options.distance = 16;
        }
    } else if (std::holds_alternative<ModelTarget>(item.target)) {
        const auto view = projectView();
        assets::image::TextureStore images(*view.cache);
        graphics::TextureLibrary textures(images);
        auto& model = item.get<ModelSession>();
        render::RenderObject object;
        if (spec.contains("animation_clip")) {
            auto animation = model.previewAnimation(NamedGeometry{spec.at("animation_clip").get<std::string>()}, textures);
            const auto time = spec.value("animation_time_ms", 0.0);
            if (!std::isfinite(time) || time < 0 || time > 1e9) error(ErrorKind::Recipe, "Invalid animation sample time");
            animation.player.seekMilliseconds(time);
            object = animation.object();
        } else {
            const auto kind = spec.value("model_preview", "editable");
            if (kind != "editable" && kind != "compiled") error(ErrorKind::Recipe, "Invalid model preview kind");
            object.model = model.previewWithTextures(kind == "compiled" ? ModelPreviewKind::Compiled : ModelPreviewKind::Editable, textures);
        }
        scene = modelCaptureScene(std::move(object), revision);
    } else if (std::holds_alternative<DefinitionTarget>(item.target)) {
        const auto view = projectView();
        render::RenderObject object;
        const auto& definition = item.get<DefinitionSession>();
        const auto target = definition.target();
        const auto found = target.family == DefinitionFamily::Npc && target.id
            ? view.npcOverrides.find(*target.id) : view.npcOverrides.end();
        object.model = found == view.npcOverrides.end() ? projectAppearance(*view.cache,definition.draft())
            : projectAppearance(*view.cache,definition.draft(),found->second);
        scene = modelCaptureScene(std::move(object), revision);
    } else error(ErrorKind::Target, "Live scene capture requires a world, model or supported definition draft");
    return {std::move(scene), std::move(options)};
}


std::shared_ptr<const render::RenderModel> Workspace::modelPreview(const std::string& name) {
    auto& item = draft(Json{{"draft", name}});
    if (!std::holds_alternative<ModelTarget>(item.target))
        error(ErrorKind::Target, "Expected model draft");
    const auto view = projectView();
    assets::image::TextureStore images(*view.cache);
    graphics::TextureLibrary textures(images);
    return item.get<ModelSession>().previewWithTextures(ModelPreviewKind::Editable, textures);
}

ModelAnimationPreview Workspace::modelAnimationPreview(const std::string& name, const NamedGeometry& clip) {
    auto& item = draft(Json{{"draft", name}});
    if (!std::holds_alternative<ModelTarget>(item.target))
        error(ErrorKind::Target, "Expected model draft");
    const auto view = projectView();
    assets::image::TextureStore images(*view.cache);
    graphics::TextureLibrary textures(images);
    return item.get<ModelSession>().previewAnimation(clip, textures);
}

const ModelSession& Workspace::modelInspection(const std::string& name) const {
    const auto& item = draft(Json{{"draft", name}});
    if (!std::holds_alternative<ModelTarget>(item.target))
        error(ErrorKind::Target, "Expected model draft");
    return *std::get<std::unique_ptr<ModelSession>>(item.session);
}

std::optional<Workspace::WorldRevision>
Workspace::modelRevision(const std::string& name) const {
    const auto found = drafts_.find(name);
    if (found == drafts_.end() ||
        !std::holds_alternative<ModelTarget>(found->second->target))
        return std::nullopt;
    const auto& item = *found->second;
    return WorldRevision{name, item.revision, item.previewRevision, item.shared};
}

const DefinitionSession& Workspace::definitionInspection(
    const std::string& name) const {

    const auto found = drafts_.find(name);

    if (found == drafts_.end() ||
        !std::holds_alternative<DefinitionTarget>(
            found->second->target)) {

        throw ForgeError(
            ErrorKind::Target,
            "Definition draft is unavailable");
    }

    restoreSealed(*found->second);
    return found->second->get<DefinitionSession>();
}

Json Workspace::committedOptions(const std::string& name) const {
    return draft(Json{{"draft",name}}).sealedOptions;
}

const ImageSession& Workspace::imageInspection(const std::string& name) const {
    const auto& item = draft(Json{{"draft",name}});
    if (!std::holds_alternative<ImageTarget>(item.target))
        error(ErrorKind::Target,"Expected image draft");
    return item.get<ImageSession>();
}

const animation::FrameSession& Workspace::frameInspection(const std::string& name) const {
    const auto& item = draft(Json{{"draft",name}});
    if (!std::holds_alternative<animation::FrameTarget>(item.target))
        error(ErrorKind::Target,"Expected frame-set draft");
    return item.get<animation::FrameSession>();
}

std::optional<Workspace::DefinitionRevision>
Workspace::definitionRevision(const std::string& name) const {
    const auto found = drafts_.find(name);
    if (found == drafts_.end() || !std::holds_alternative<DefinitionTarget>(found->second->target))
        return std::nullopt;
    return documentRevision(name);
}

std::optional<Workspace::AssetDocumentRevision>
Workspace::documentRevision(const std::string& name) const {
    const auto found = drafts_.find(name);
    if (found == drafts_.end() || !found->second->assetDocument())
        return std::nullopt;
    const auto& item = *found->second;

    const auto canChangeHistory = [&](std::size_t index) {
        if (item.delivered) return false;
        if (item.historyPolicy == "personal") return item.transactionAuthors.at(index) == localEditor_;
        return true;
    };
    return DefinitionRevision{
        name, item.revision, item.previewRevision, item.shared, item.delivered,
        item.historyCursor > 0 && canChangeHistory(item.historyCursor-1),
        item.historyCursor < item.transactions.size() && canChangeHistory(item.historyCursor)
    };
}


}
