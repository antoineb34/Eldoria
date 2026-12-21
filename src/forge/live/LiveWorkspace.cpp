#include "live/LiveWorkspace.h"
#include "live/DocumentLifecycle.h"

#include <algorithm>
#include <array>
#include <cctype>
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
#include "definition/DefinitionSession.h"
#include "definition/DefinitionFields.h"
#include "diagnostics/Privacy.h"
#include "diagnostics/Telemetry.h"
#include "image/ImageSession.h"
#include "inspection/WorldInspection.h"
#include "model/ModelSession.h"

namespace eld::forge::live {
namespace fs = std::filesystem;
namespace diag = diagnostics;
namespace {
using Json = nlohmann::json;

constexpr auto MaxJournal = 64 * 1024 * 1024;
constexpr auto MaxCommands = 4096;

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

void copyNativeCache(const cache::Cache& source, const fs::path& destination) {
    fs::create_directory(destination);
    const auto root = source.list().front().path.parent_path();
    fs::copy_file(root / "main_file_cache.dat", destination / "main_file_cache.dat");
    for (const auto& index : source.list()) fs::copy_file(index.path, destination / index.path.filename());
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

}

struct Workspace::Agent {
    std::string token;
    std::optional<Clock::time_point> seen;
    std::optional<std::string> activeDraft;
    mutable bool diagnosedConnected = false;
};

struct Workspace::Record {
    Json request;
    Json result;
};

struct Workspace::Overlay {
    fs::path root;
    cache::Cache cache;
    std::unique_ptr<Overlay> older;

    Overlay(const fs::path& state, const cache::Cache& source) : root(create(state)), cache(copy(source)) {}
    ~Overlay() { std::error_code ignored; fs::remove_all(root, ignored); }

private:
    static fs::path create(const fs::path& state) {
        auto path = (state / "preview-XXXXXX").string();
        if (!::mkdtemp(path.data())) throw std::runtime_error("Cannot create disposable Forge preview");
        return path;
    }

    cache::Cache copy(const cache::Cache& source) {
        try {
            std::ofstream marker(root / ".forge-live-preview");
            if (!(marker << "Disposable Forge preview\n")) throw std::runtime_error("Cannot mark preview directory");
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
    std::string owner;
    Json journal;
    CommandTarget target;
    std::variant<std::monostate, std::unique_ptr<ImageSession>, std::unique_ptr<ModelSession>,
        std::unique_ptr<animation::FrameSession>, std::unique_ptr<DefinitionSession>, std::unique_ptr<WorldInspection>> session;
    std::unique_ptr<WorldCapture> capture;
    std::uint64_t revision = 0;
    std::uint64_t previewRevision = 0;
    bool delivered = false;
    bool shared = false;
    Json focus = nullptr;
    std::vector<std::size_t> transactions;
    std::size_t historyCursor = 0;
    std::vector<std::string> transactionAuthors;
    std::string historyPolicy = "personal";
    bool reservationsEnabled = false;
    Json reservations = Json::object();

    // Editor working copies are journaled for crash recovery, but are not
    // logically saved until an explicit document checkpoint. Legacy/agent
    // drafts keep their existing live publication semantics.
    struct Checkpoint {
        Json recipe;
        std::vector<std::size_t> transactions;
        std::vector<std::string> authors;
    };
    DocumentLifecycle documentLifecycle;
    std::optional<Checkpoint> documentCheckpoint;

    bool assetDocument() const {
        return std::holds_alternative<DefinitionTarget>(target) ||
               std::holds_alternative<ModelTarget>(target);
    }

    void inheritDocumentState(const Draft& previous) {
        documentLifecycle=previous.documentLifecycle;
        documentCheckpoint=previous.documentCheckpoint;
    }

    void markDocumentEdit(const std::string& agent) {
        documentLifecycle.edited(agent==owner);
    }

    void checkpointDocument() {
        const Checkpoint next{activeRecipe(),
            std::vector<std::size_t>(transactions.begin(),transactions.begin()+historyCursor),
            std::vector<std::string>(transactionAuthors.begin(),transactionAuthors.begin()+historyCursor)};
        documentCheckpoint=next;
        documentLifecycle.saved();
    }

    void requireRegionAccess(const std::string& agent) const {
        if (!reservationsEnabled || agent == owner) return;
        // Conservative whole-target guard until command write sets are authoritative.
        for (const auto& [region, assignee] : reservations.items()) {
            if (assignee != agent)
                error(ErrorKind::Conflict, "Region " + region + " is reserved by " + assignee.get<std::string>());
        }
    }

    template<class T>
    T& get() { return *std::get<std::unique_ptr<T>>(session); }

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
        return {{"owner", owner}, {"target", journal.at("target")}, {"revision", revision},
                {"preview_revision", previewRevision}, {"delivered", delivered}, {"shared", shared},
                {"history_policy", historyPolicy},
                {"reservations_enabled", reservationsEnabled},
                {"reservations", reservations},
                {"history_cursor", historyCursor},
                {"document_managed", documentLifecycle.managed}, {"document_dirty", documentLifecycle.dirty && !delivered},
                {"document_saved", documentCheckpoint.has_value()}, {"document_collaborator_edited", documentLifecycle.collaboratorEdited},
                {"transaction_authors", transactionAuthors},
                {"can_undo", historyCursor > 0},
                {"can_redo", historyCursor < transactions.size()},
                {"working_area", focus}};
    }
};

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

void Workspace::save(const Json& entry) {
    const diag::Scope profile(diag::Stage::JournalWrite);
    const auto bytes = entry.dump() + '\n';
    const auto offset = ::lseek(journal_.get(), 0, SEEK_END);
    if (offset < 0 || static_cast<std::size_t>(offset) + bytes.size() > MaxJournal) {
        journalFailed_ = true;
        throw std::runtime_error("Forge journal reached its storage limit");
    }
    std::size_t total = 0;
    while (total != bytes.size()) {
        const auto written = ::write(journal_.get(), bytes.data() + total, bytes.size() - total);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) {
            journalFailed_ = true;
            throw std::runtime_error("Cannot append Forge journal");
        }
        total += static_cast<std::size_t>(written);
    }
    if (::fsync(journal_.get()) != 0) {
        journalFailed_ = true;
        throw std::runtime_error("Cannot sync Forge journal");
    }
}

void Workspace::recover() {
    const diag::Scope profile(diag::Stage::Recovery);
    std::uint64_t replayed = 0;
    const auto header = Json{{"format", "eldoria.forge.live.journal"}, {"version", 1},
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
    if (!std::getline(stream, line) || stream.eof() || Json::parse(line) != header) {
        throw std::runtime_error("Forge journal requires its original cache snapshot and world builder");
    }
    auto complete = stream.tellg();
    while (std::getline(stream, line) && !stream.eof()) {
        complete = stream.tellg();
        const auto entry = Json::parse(line);
        ++replayed;
        const auto name = entry.at("agent").get<std::string>();
        const auto action = entry.at("action");
        if (action == "join") {
            agents_.emplace(name, Agent{entry.at("token").get<std::string>(), {}});
            ++change_;
        } else if (action == "change") {
            const auto& request = entry.at("request");
            const auto& saved = entry.at("result");
            const bool didChange = saved.value("ok", false);
            if (didChange) {
                auto result = change(name, request);
                if (result.contains("category") || result.at("revision") != saved.at("revision") ||
                    (result.contains("assets") && result.at("assets") != saved.at("assets"))) {
                    throw std::runtime_error("Accepted Forge command differs during recovery");
                }
                if (result.value("removed",false)) {
                    const auto removed=request.at("draft").get<std::string>();
                    for (auto& [_,participant]:agents_)
                        if (participant.activeDraft==removed) participant.activeDraft.reset();
                } else agents_.at(name).activeDraft = request.at("draft").get<std::string>();
                ++change_;
            }
            const auto id = request.at("id").get<std::string>();
            if (didChange) accepted_.emplace(std::pair{name, id}, Record{request, saved});
        }
    }
    if (static_cast<std::streamoff>(complete) != length &&
        (::ftruncate(journal_.get(), static_cast<off_t>(complete)) != 0 || ::fsync(journal_.get()) != 0)) {
        throw std::runtime_error("Cannot repair the incomplete Forge journal tail");
    }
    diag::Operation::count("recovery_records", replayed);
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
        agents.push_back({{"agent", name}, {"connected", connected}, {"active_draft", agent.activeDraft ? Json(*agent.activeDraft) : Json(nullptr)}});
    }
    auto drafts = Json::object();
    for (const auto& [name, item] : drafts_) drafts[name] = item->summary();
    return {{"ok", true}, {"version", 1}, {"change", change_}, {"source_snapshot", sourceSnapshot_},
        {"project",options_.project.string()},
        {"world_builder", options_.worldBuilder}, {"world", world_ ? Json(*world_) : Json(nullptr)},
        {"agents", std::move(agents)}, {"drafts", std::move(drafts)}};
}

Workspace::Draft& Workspace::draft(const Json& request) {
    return const_cast<Draft&>(std::as_const(*this).draft(request));
}

const Workspace::Draft& Workspace::draft(const Json& request) const {
    auto name = request.value("draft", world_.value_or(""));
    const auto found = drafts_.find(name);
    if (found == drafts_.end()) error(ErrorKind::Target, "Forge draft is absent: " + name);
    return *found->second;
}

std::unique_ptr<Workspace::Draft> Workspace::makeDraft(const cache::Cache& cache, std::string owner,
    const Json& input, const std::vector<PublishedAsset>& assets, const std::vector<std::size_t>& transactions) const {
    const diag::Scope profile(diag::Stage::AssetLoad);
    auto draft = std::make_unique<Draft>();
    draft->owner = std::move(owner);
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
        draft->execute(parseRecipe(recipe(input.at("target"), std::move(batch)), assets));
    }
    if (first != commands.size()) throw std::logic_error("Live Forge transaction boundaries are incomplete");
    draft->transactions = transactions;
    draft->historyCursor = transactions.size();
    return draft;
}

Json Workspace::deliver(const std::string& name, Draft& item, const Json& options) {
    if (std::holds_alternative<WorldTarget>(item.target)) {
        error(ErrorKind::Target, "Export the world draft with the delivered assets");
    }
    auto steps = steps_;
    steps.push_back({{"name", name}, {"recipe", item.activeRecipe()}, {"options", options}});
    const auto start = Clock::now();
    auto preview = diag::measure(diag::Stage::CacheCopy, [&] { return std::make_unique<Overlay>(options_.state, source_); });
    const auto copied = Clock::now();
    const auto result = PublicationPlan::readSelfContained(plan(steps).dump()).publish(preview->cache, sourceSnapshot_);
    const auto verified = Clock::now();
    decltype(drafts_) refreshed;
    {
        const diag::Scope reload(diag::Stage::DependencyReload);
        for (const auto& [key, previous] : drafts_) {
            const bool delivered = key == name || previous->delivered;
            // Delivered sessions remain as authored. Replaying a create/update against the new
            // overlay would turn its original source and identity into a different draft.
            if (delivered) continue;
            const std::vector<std::size_t> activeTransactions(
                previous->transactions.begin(),
                previous->transactions.begin() + previous->historyCursor);

            auto current = makeDraft(
                preview->cache, previous->owner,
                previous->activeRecipe(), result.assets,
                activeTransactions);

            current->journal = previous->journal;
            current->transactions = previous->transactions;
            current->historyCursor = previous->historyCursor;
            current->transactionAuthors = previous->transactionAuthors;
            current->inheritDocumentState(*previous);
            current->historyPolicy = previous->historyPolicy;
            current->reservationsEnabled = previous->reservationsEnabled;
            current->reservations = previous->reservations;
            current->shared = previous->shared;
            current->revision = previous->revision;
            current->previewRevision = previous->previewRevision + 1;
            current->focus = previous->focus;
            refreshed.emplace(key, std::move(current));
        }
    }
    diag::Operation::count("reloaded_drafts", refreshed.size());
    auto output = Json::parse(writePublicationResult(result, false));
    output["copy_us"] = std::chrono::duration_cast<std::chrono::microseconds>(copied - start).count();
    output["publication_plan_us"] = std::chrono::duration_cast<std::chrono::microseconds>(verified - copied).count();
    output["reload_us"] = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - verified).count();
    for (auto& [key, refreshedDraft] : refreshed) drafts_.at(key).swap(refreshedDraft);
    item.delivered = true;
    assets_ = result.assets;
    steps_.swap(steps);
    // Keep older overlays alive for delivered sessions whose previews still use them.
    if (overlay_) preview->older = std::move(overlay_);
    overlay_ = std::move(preview);
    return output;
}

Json Workspace::exportPlan() const {
    auto steps = steps_;

    for (const auto& [name, item] : drafts_) {
        if (item->delivered || !std::holds_alternative<DefinitionTarget>(item->target))
            continue;
        if (item->documentLifecycle.managed) {
            if (item->documentCheckpoint && (!item->documentCheckpoint->recipe.at("commands").empty() ||
                    !std::get<DefinitionTarget>(item->target).id))
                steps.push_back({{"name",name},{"recipe",item->documentCheckpoint->recipe}});
        } else if (item->historyCursor>0) {
            steps.push_back({{"name",name},{"recipe",item->activeRecipe()}});
        }
    }

    if (world_) steps.push_back({{"name", *world_}, {"recipe", drafts_.at(*world_)->activeRecipe()}});
    return plan(std::move(steps));
}

Json Workspace::change(const std::string& agent, const Json& request, const CommandSequence* native) {
    const auto op = request.at("op").get<std::string>();
    const auto name = identifier(request.at("draft"));
    if (op == "open") {
        if (drafts_.size() >= 32 || drafts_.contains(name) || discardedDocuments_.contains(name)) error(ErrorKind::Conflict, "Forge draft name is unavailable");
        auto input = recipe(request.at("target"));
        requireSelfContained(input);
        const bool world = input.at("target").at("type") == "world";
        if (world && (world_ || agent != options_.worldBuilder)) {
            error(ErrorKind::Conflict, "Only the designated world builder can open the shared world draft");
        }
        const bool shared = request.value("shared", false);

        auto item = makeDraft(cache(), agent, input, assets_);

        if (shared && !world &&
            !std::holds_alternative<DefinitionTarget>(item->target) &&
            !std::holds_alternative<ModelTarget>(item->target)) {
            error(ErrorKind::Target,
                  "Shared editing supports world, definition and model drafts");
        }

        // Prevent two active drafts from independently
        // editing the same existing native definition.
        if (const auto* target =
                std::get_if<DefinitionTarget>(&item->target);
            target && target->id) {

            for (const auto& [existingName, existing] : drafts_) {
                const auto* previous =
                    std::get_if<DefinitionTarget>(
                        &existing->target);

                if (previous &&
                    previous->family == target->family &&
                    previous->id == target->id) {

                    error(ErrorKind::Conflict,
                          "Definition already has a draft: " +
                          existingName);
                }
            }
        }
        item->shared = shared;
        item->documentLifecycle.open(request.value("document",false));
        if (item->documentLifecycle.managed && !item->assetDocument())
            error(ErrorKind::Target,"Document checkpoints require a model or definition draft");
        auto result = item->summary();
        diag::Operation::draft(item->journal.at("target"), item->revision, item->previewRevision);
        drafts_.emplace(name, std::move(item));
        if (world) world_ = name;
        return result;
    }
    auto& item = draft(request);
    diag::Operation::draft(item.journal.at("target"), item.revision, item.previewRevision);
    const bool sharedEdit =
        item.shared &&
        (std::holds_alternative<WorldTarget>(item.target) ||
         std::holds_alternative<DefinitionTarget>(item.target) ||
         std::holds_alternative<ModelTarget>(item.target)) &&
        (op == "apply" || op == "undo" || op == "redo" || op == "reset_definition");

    if (item.owner != agent && !sharedEdit) {
        error(ErrorKind::Conflict,
              "Forge draft is owned by " + item.owner);
    }
    const auto expected = number(request.at("revision"), UINT64_MAX);
    if (expected != item.revision) {
        return {{"category","conflict"}, {"message","Forge draft revision changed"}, {"draft",name},
            {"expected_revision",expected}, {"actual_revision",item.revision}};
    }
    if (item.delivered) error(ErrorKind::Conflict, "The delivered Forge draft is frozen");
    if (op == "save_document" || op == "discard_document") {
        if (!item.assetDocument() || item.owner!=agent)
            error(ErrorKind::Target,"Document checkpoints require an owned model or definition draft");
        if (op=="save_document") {
            item.checkpointDocument();
            ++item.revision;
            return item.summary();
        }
        const auto action=item.documentLifecycle.discard(item.documentCheckpoint.has_value());
        if (action==DocumentDiscard::Unmanaged)
            error(ErrorKind::Conflict,"Legacy live drafts cannot be discarded; save a checkpoint first");
        if (action==DocumentDiscard::CollaboratorConflict)
            error(ErrorKind::Conflict,"A collaborator changed this document since its checkpoint; save before closing");
        if (action==DocumentDiscard::Remove) {
            const auto revision=item.revision+1;
            discardedDocuments_.insert(name);
            drafts_.erase(name);
            return {{"revision",revision},{"removed",true}};
        }
        if (action==DocumentDiscard::Keep) return item.summary();
        const auto& saved=*item.documentCheckpoint;
        auto replacement=makeDraft(cache(),item.owner,saved.recipe,assets_,saved.transactions);
        replacement->transactionAuthors=saved.authors;
        replacement->shared=item.shared;
        replacement->historyPolicy=item.historyPolicy;
        replacement->revision=item.revision+1;
        replacement->previewRevision=item.previewRevision+1;
        replacement->inheritDocumentState(item);
        replacement->documentLifecycle.saved();
        auto result=replacement->summary();
        drafts_.at(name).swap(replacement);
        return result;
    }
    if (op == "deliver") {
        auto result = deliver(name, item, request.value("options", Json::object()));
        result["revision"] = ++item.revision;
        return result;
    }
    if (op == "reservations" || op == "reserve_region") {
        if (agent != item.owner) error(ErrorKind::Conflict, "Only the owner manages reservations");
        const auto* target = std::get_if<WorldTarget>(&item.target);
        if (!target) error(ErrorKind::Target, "Reservations require a world draft");
        if (op == "reservations") {
            item.reservationsEnabled = request.at("enabled").get<bool>();
        } else {
            const auto id = number<std::uint16_t>(request.at("region"), 65535);
            if (std::find(target->regions.begin(), target->regions.end(), id) == target->regions.end())
                error(ErrorKind::Target, "Region is outside the draft");
            const auto key = std::to_string(id);
            const auto& value = request.at("assignee");
            if (value.is_null()) item.reservations.erase(key);
            else {
                const auto assignee = identifier(value);
                if (!agents_.contains(assignee)) error(ErrorKind::Target, "Unknown participant");
                item.reservations[key] = assignee;
            }
        }
        ++item.revision;
        return item.summary();
    }
    if (op == "expand_world") {
        if (agent != item.owner)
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

        auto active = item.activeRecipe();
        active["target"] = full["target"];

        const std::vector<std::size_t> batches(
            item.transactions.begin(),
            item.transactions.begin() + item.historyCursor);

        auto replacement = makeDraft(
            cache(), item.owner, active, assets_, batches);

        replacement->journal = std::move(full);
        replacement->transactions = item.transactions;
        replacement->historyCursor = item.historyCursor;
        replacement->transactionAuthors = item.transactionAuthors;
        replacement->inheritDocumentState(item);
        replacement->historyPolicy = item.historyPolicy;
        replacement->reservationsEnabled = item.reservationsEnabled;
        replacement->reservations = item.reservations;
        replacement->shared = item.shared;
        replacement->focus = item.focus;
        replacement->revision = item.revision + 1;
        replacement->previewRevision = item.previewRevision + 1;

        auto result = replacement->summary();
        drafts_.at(name).swap(replacement);
        return result;
    }

    if (op == "history_policy") {
        if (agent != item.owner)
            error(ErrorKind::Conflict,
                  "Only the draft owner can change history permissions");

        if (!std::holds_alternative<WorldTarget>(item.target) &&
            !std::holds_alternative<DefinitionTarget>(item.target) &&
            !std::holds_alternative<ModelTarget>(item.target))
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

    if (!recovering_ && (op == "undo" || op == "redo"))
        item.requireRegionAccess(agent);

    if (op == "undo" || op == "redo") {
        if (!std::holds_alternative<WorldTarget>(item.target) &&
            !std::holds_alternative<DefinitionTarget>(item.target) &&
            !std::holds_alternative<ModelTarget>(item.target))
            error(ErrorKind::Target,
                  "History requires a world, definition or model draft");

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

        if (!recovering_ &&
            item.historyPolicy == "owner_only" &&
            agent != item.owner)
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
            cache(), item.owner, active, assets_, batches);

        replacement->journal = item.journal;
        replacement->transactions = item.transactions;
        replacement->historyCursor = cursor;
        replacement->transactionAuthors = item.transactionAuthors;
        replacement->inheritDocumentState(item);
        replacement->historyPolicy = item.historyPolicy;
        replacement->reservationsEnabled = item.reservationsEnabled;
        replacement->reservations = item.reservations;
        replacement->shared = item.shared;
        replacement->revision = item.revision + 1;
        replacement->previewRevision = item.previewRevision + 1;
        replacement->focus = nullptr;
        replacement->markDocumentEdit(agent);

        auto result = replacement->summary();
        drafts_.at(name).swap(replacement);
        return result;
    }

    if (op != "apply" && op != "reset_definition") error(ErrorKind::Recipe, "Unknown Forge draft operation");
    Json commands;
    if (op == "reset_definition") {
        const auto* target = std::get_if<DefinitionTarget>(&item.target);
        if (!target || !target->id)
            error(ErrorKind::Target, "Reset requires an existing native definition");
        DefinitionSession original(source_, *target);
        auto fields = definitionFields(original.draft());
        if (request.contains("fields")) {
            const auto& selected = request.at("fields");
            if (!selected.is_array() || selected.empty())
                error(ErrorKind::Recipe, "Expected nonempty reset field names");
            auto subset = Json::object();
            for (const auto& field : selected) {
                const auto key = field.get<std::string>();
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
    auto next = recipe(item.journal.at("target"), commands);
    const auto start = Clock::now();
    requireSelfContained(next);
    std::optional<CommandSequence> decoded;
    if (native) {
        const auto* expected = std::get_if<WorldTarget>(&item.target);
        const auto* supplied = std::get_if<WorldTarget>(&native->target);
        if (!expected || !supplied || *expected != *supplied)
            error(ErrorKind::Target, "Native command target differs from draft");
    } else {
        decoded.emplace(parseRecipe(next, assets_));
    }
    const auto& sequence = native ? *native : *decoded;

    // Authorize a single sculpt operation against its actual
    // native-region dependencies before mutating the draft.
    if (!recovering_ && item.reservationsEnabled &&
        agent != item.owner && !item.reservations.empty()) {

        const SculptTerrain* sculpt = nullptr;

        if (sequence.commands.size() == 1) {
            if (const auto* command =
                    std::get_if<WorldCommand>(
                        &sequence.commands.front())) {
                sculpt = std::get_if<SculptTerrain>(command);
            }
        }

        if (sculpt &&
            std::holds_alternative<WorldTarget>(item.target)) {

            const auto& inspection =
                item.get<WorldInspection>();

            const auto& session = inspection.session();

            TerrainStroke stroke;
            stroke.generation = session.generation();
            stroke.sourcePlane = sculpt->sourcePlane;
            stroke.brush = sculpt->brush;
            stroke.dabs = sculpt->dabs;

            const auto preview = session.previewTerrain(
                stroke, inspection.world(), {});

            const auto authorize = [&](std::uint16_t region) {
                const auto key = std::to_string(region);
                const auto found = item.reservations.find(key);

                if (found != item.reservations.end() &&
                    *found != agent) {
                    error(ErrorKind::Conflict,
                          "Region " + key +
                          " is reserved by " +
                          found->get<std::string>());
                }
            };

            for (const auto& finding : preview.findings) {
                if (finding.kind == TerrainFinding::Kind::Error)
                    error(ErrorKind::Operation, finding.message);
            }

            for (const auto region :
                 preview.dependencies.nativeRegions)
                authorize(region);

            for (const auto& region : preview.regions)
                authorize(region.id);

        } else {
            // Commands without verified write sets retain
            // conservative protection.
            item.requireRegionAccess(agent);
        }
    }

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

    const auto changed = item.execute(sequence);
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
    result["changed_regions"] = changed;
    result["recipe_and_references_us"] = std::chrono::duration_cast<std::chrono::microseconds>(parsed - start).count();
    result["execute_us"] = std::chrono::duration_cast<std::chrono::microseconds>(executed - parsed).count();
    return result;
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

    const auto& name = options_.worldBuilder;

    if (const auto found = agents_.find(name);
        found != agents_.end()) {
        found->second.seen = Clock::now();
        return found->second.token;
    }

    return run({{"op","join"},{"agent",name}})
        .at("session").get<std::string>();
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
        return status();
    }
    if (op == "join") {
        const auto name = identifier(input.at("agent"));
        if (agents_.size() >= 64 || agents_.contains(name)) {
            error(ErrorKind::Conflict, "Agent name is already reserved; reconnect with its session token");
        }
        const auto key = token();
        save({{"action","join"},{"agent",name},{"token",key}});
        agents_.emplace(name, Agent{key, Clock::now(), {}, diag::Operation::enabled()});
        diag::Operation::agent(name);
        diag::Operation::connect(name, "connected");
        ++change_;
        return {{"ok",true},{"agent",name},{"session",key},{"world_builder",name == options_.worldBuilder}};
    }
    if (op == "inspect" && !input.contains("session") && input.value("query", "summary") == "summary")
        return inspect(input);
    const auto agent = authenticate(input);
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
            Json::parse(CommandWriter{}.write(parseRecipe(active, assets_)));
        return {{"ok",true},{"recipe",output},{"revision",item.revision}};
    }
    if (op == "export-plan") {
        if (agent != options_.worldBuilder) error(ErrorKind::Conflict, "Only the world builder can export the publication plan");
        return {{"ok",true},{"plan",exportPlan()},{"source_snapshot",sourceSnapshot_}};
    }
    if (op == "inspect") return inspect(input);
    if (op != "open" && op != "apply" && op != "reset_definition" && op != "deliver" && op != "save_document" && op != "discard_document" && op != "undo" && op != "redo" && op != "history_policy" && op != "expand_world" && op != "reservations" && op != "reserve_region") error(ErrorKind::Recipe, "Unknown live Forge operation");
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
    try {
        result = change(agent, request, native);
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
    save({{"action","change"},{"agent",agent},{"request",request},{"result",result}});
    if (success) {
        if (result.value("removed",false)) {
            const auto removed=request.at("draft").get<std::string>();
            for (auto& [_,participant]:agents_)
                if (participant.activeDraft==removed) participant.activeDraft.reset();
        } else agents_.at(agent).activeDraft = request.at("draft").get<std::string>();
        ++change_;
        accepted_.emplace(key, Record{std::move(request), result});
    }
    return result;
}

Json Workspace::inspect(const Json& request) {
    auto& item = draft(request);
    diag::Operation::draft(item.journal.at("target"), item.revision, item.previewRevision);
    const auto query = request.value("query", "summary");
    const auto arguments = request.value("arguments", Json::object());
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
        } else if (std::holds_alternative<DefinitionTarget>(item.target)) {
            const auto& session = item.get<DefinitionSession>();
            result["fields"] = Json::parse(session.inspect());
            result["modified"] = session.modified();
        } else if (std::holds_alternative<animation::FrameTarget>(item.target)) {
            auto ids = Json::array();
            for (const auto& frame : item.get<animation::FrameSession>().draft().frames) ids.push_back(frame.id);
            result["frame_ids"] = std::move(ids);
        } else {
            result["regions"] = item.get<WorldInspection>().regions();
            result["built_regions"] = item.capture->builtRegions();
        }
    } else if (query == "definition_native") {
        if (!std::holds_alternative<DefinitionTarget>(item.target))
            error(ErrorKind::Target, "Native definition encoding requires a definition draft");
        const auto& session = item.get<DefinitionSession>();
        result = {{"bytes", session.nativeEncoding()}, {"modified", session.modified()},
                  {"revision", item.revision}, {"preview_revision", item.previewRevision}};
    } else if (query == "definition_original") {
        const auto* target = std::get_if<DefinitionTarget>(&item.target);
        if (!target || !target->id)
            error(ErrorKind::Target, "Original requires an existing native definition");
        DefinitionSession original(source_, *target);
        const auto baseline = definitionFields(original.draft());
        const auto current = definitionFields(item.get<DefinitionSession>().draft());
        result = {{"original", baseline}, {"current", current},
                  {"modified", baseline != current}, {"diff", Json::diff(baseline, current)}};
    } else if (query == "validate") {
        const diag::Scope profile(diag::Stage::Validation);
        if (std::holds_alternative<ModelTarget>(item.target)) result = validation(item.get<ModelSession>().validate());
        else if (std::holds_alternative<ImageTarget>(item.target)) result = validation(item.get<ImageSession>().validate());
        else if (std::holds_alternative<DefinitionTarget>(item.target)) result = validation(item.get<DefinitionSession>().validate());
        else if (std::holds_alternative<WorldTarget>(item.target)) result = validation(item.get<WorldInspection>().session().validate());
        else {
            const auto& frames = item.get<animation::FrameSession>().draft();
            const auto bytes = assets::animation::FrameEncoder{}.encode(frames);
            result = {{"valid",true},{"native_bytes",bytes.size()}};
        }
    } else if (std::holds_alternative<WorldTarget>(item.target)) {
        const auto& world = item.get<WorldInspection>();
        if (query == "tile") {
            result = world.tile(tilePosition(arguments), {.5f,.5f});
        } else if (query == "regions") {
            result = world.regions(arguments.value("group",""));
        } else if (query == "path") {
            const auto first = tilePosition(arguments.at("from"));
            const auto last = tilePosition(arguments.at("to"));
            result = world.path({first.x, first.y, first.sourcePlane}, {last.x, last.y, last.sourcePlane});
        } else if (query == "placements") {
            const auto p = tilePosition(arguments);
            const WorldArea area{p.x,p.y,number(arguments.at("width"),16384),number(arguments.at("height"),16384),p.sourcePlane};
            result = world.placements(area, number(arguments.value("limit",Json(100u)),250u),
                number(arguments.value("offset",Json(0u)),UINT32_MAX));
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
    return std::pair{item.get<ImageSession>().draft(), item.revision};
}

std::pair<CaptureScene, CaptureRequest> Workspace::prepareCapture(const Json& request) {
    auto& item = draft(request);
    const auto spec = request.value("capture", Json::object());
    auto options = parseCaptureRequest(spec);
    if (options.depth || options.normals || options.identification || options.wireframe ||
        spec.contains("focus_placement") || spec.contains("focus_group") || spec.contains("model_compile")) {
        error(ErrorKind::Recipe, "Use standalone Forge capture for diagnostic bundles, placement or group focus, or model compile options");
    }
    const auto revision = std::to_string(item.revision);
    CaptureScene scene;
    if (const auto* world = std::get_if<WorldTarget>(&item.target)) {
        if (world->regions.empty() && !spec.contains("region")) {
            error(ErrorKind::Target, "World capture needs a centre region");
        }
        const auto region = spec.contains("region") ? number<std::uint16_t>(spec.at("region"), 65535) : world->regions.front();
        const auto plane = spec.contains("plane") ? number(spec.at("plane"), 3) : 0;
        scene = item.capture->scene(region, plane, revision);
        if (spec.contains("focus_tile")) {
            if (options.focus || options.view == CaptureView::Explicit) {
                error(ErrorKind::Recipe, "A tile focus requires one preset capture camera target");
            }
            auto tile = spec.at("focus_tile");
            tile["plane"] = tile.at("source_plane");
            const auto focus = tilePosition(tile);
            const auto sample = item.get<WorldInspection>().tile(focus, {.5f,.5f});
            options.focus = math::Vec3{focus.x+.5f-scene.origin->x, sample.at("world_elevation").get<float>(),
                                       scene.origin->y-focus.y-.5f};
            if (!options.distance) options.distance = 16;
        }
    } else if (std::holds_alternative<ModelTarget>(item.target)) {
        auto& model = item.get<ModelSession>();
        render::RenderObject object;
        if (spec.contains("animation_clip")) {
            auto animation = model.previewAnimation(NamedGeometry{spec.at("animation_clip").get<std::string>()});
            const auto time = spec.value("animation_time_ms", 0.0);
            if (!std::isfinite(time) || time < 0 || time > 1e9) error(ErrorKind::Recipe, "Invalid animation sample time");
            animation.player.seekMilliseconds(time);
            object = animation.object();
        } else {
            const auto kind = spec.value("model_preview", "editable");
            if (kind != "editable" && kind != "compiled") error(ErrorKind::Recipe, "Invalid model preview kind");
            object.model = model.preview(kind == "compiled" ? ModelPreviewKind::Compiled : ModelPreviewKind::Editable);
        }
        scene = modelCaptureScene(std::move(object), revision);
    } else error(ErrorKind::Target, "Live scene capture requires a world or model draft");
    return {std::move(scene), std::move(options)};
}


std::shared_ptr<const render::RenderModel> Workspace::modelPreview(const std::string& name) {
    auto& item = draft(Json{{"draft", name}});
    if (!std::holds_alternative<ModelTarget>(item.target))
        error(ErrorKind::Target, "Expected model draft");
    return std::get<std::unique_ptr<ModelSession>>(item.session)->preview(ModelPreviewKind::Editable);
}

ModelAnimationPreview Workspace::modelAnimationPreview(const std::string& name, const NamedGeometry& clip) {
    auto& item = draft(Json{{"draft", name}});
    if (!std::holds_alternative<ModelTarget>(item.target))
        error(ErrorKind::Target, "Expected model draft");
    return std::get<std::unique_ptr<ModelSession>>(item.session)->previewAnimation(clip);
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

    return *std::get<std::unique_ptr<DefinitionSession>>(found->second->session);
}

std::optional<Workspace::DefinitionRevision>
Workspace::definitionRevision(
    const std::string& name) const {

    const auto found = drafts_.find(name);

    if (found == drafts_.end() ||
        !std::holds_alternative<DefinitionTarget>(
            found->second->target))
        return std::nullopt;

    const auto& item = *found->second;

    const auto canChangeHistory = [&](std::size_t index) {
        if (item.delivered) return false;
        if (item.historyPolicy == "owner_only") return item.owner == options_.worldBuilder;
        if (item.historyPolicy == "personal") return item.transactionAuthors.at(index) == options_.worldBuilder;
        return true;
    };
    return DefinitionRevision{
        name, item.revision, item.previewRevision, item.shared, item.delivered,
        item.historyCursor > 0 && canChangeHistory(item.historyCursor-1),
        item.historyCursor < item.transactions.size() && canChangeHistory(item.historyCursor)
    };
}


}
