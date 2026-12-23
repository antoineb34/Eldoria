#include "capture/DraftCheckpoint.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <fcntl.h>
#include <limits>
#include <unordered_set>
#include <utility>
#include <system_error>
#include <unistd.h>
#include <sys/stat.h>

#include <nlohmann/json.hpp>

#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "inspection/WorldInspection.h"
#include "publication/PublicationPlan.h"

namespace eld::forge {
namespace {

using nlohmann::json;
constexpr std::size_t ManifestLimit = 1024*1024;
constexpr std::array CameraViews{"front","back","left","right","top","three-quarter","iso","ground","orbit","seam"};

bool isFingerprint(std::string_view value) {
    return value.size() == 64 && value.find_first_not_of("0123456789abcdef") == value.npos;
}

void validatePayload(const DraftCheckpoint& checkpoint) {
    const auto text = [](std::string_view s, std::size_t maximum) {
        return !s.empty() && s.size() <= maximum &&
            std::ranges::none_of(s,[](unsigned char c) { return c < 32 || c == 127; });
    };
    if (!checkpoint.generation || !text(checkpoint.workspace,checkpoint.plan ? 4096 : 128) || !text(checkpoint.summary,512) ||
        !isFingerprint(checkpoint.baseRevision) ||
        checkpoint.plane < 0 || checkpoint.plane > 3 ||
        (checkpoint.cameraView && static_cast<std::size_t>(*checkpoint.cameraView) >= CameraViews.size())) {
        throw ForgeError(ErrorKind::Recipe,"Invalid checkpoint identity, summary, camera or plane");
    }
    if (checkpoint.plan) {
        const auto absolute = [&](const std::filesystem::path& path) {
            return text(path.string(),4096) && path.is_absolute() && path == path.lexically_normal();
        };
        if (!absolute(checkpoint.workspace) || !absolute(checkpoint.plan->project) ||
            !absolute(checkpoint.plan->cache) || !isFingerprint(checkpoint.plan->candidateRevision)) {
            throw ForgeError(ErrorKind::Recipe,"Invalid plan checkpoint context or candidate revision");
        }
        return;
    }
    const auto* target = std::get_if<WorldTarget>(&checkpoint.recipe.target);
    if (!target || std::ranges::find(target->regions,checkpoint.region) == target->regions.end()) {
        throw ForgeError(ErrorKind::Target,"Checkpoint focus must be one of its world recipe targets");
    }
    for (const auto& command : checkpoint.recipe.commands) {
        const auto* world = std::get_if<WorldCommand>(&command);
        const auto* imported = world ? std::get_if<ImportRegion>(world) : nullptr;
        if (!world || (imported && !imported->selfContained())) {
            throw ForgeError(ErrorKind::Recipe,"Observation accepts self-contained world recipes without external reads");
        }
    }
}

CommandSequence checkpointRecipe(std::uint16_t focus, const PublicationResult& result) {
    WorldTarget target{{focus}};
    for (const auto& asset : result.assets) {
        if (const auto* world = std::get_if<WorldTarget>(&asset.identity)) {
            for (auto region : world->regions) {
                if (std::ranges::find(target.regions,region) == target.regions.end()) target.regions.push_back(region);
            }
        }
    }
    return {std::move(target),{}};
}

template<class T>
T getUnsigned(const json& value, std::string_view field, std::uint64_t maximum) {
    const auto& node = value.at(field);
    if (!node.is_number_unsigned() || node.get<std::uint64_t>() > maximum) {
        throw ForgeError(ErrorKind::Recipe,"Invalid checkpoint number: "+std::string(field));
    }
    return node.get<T>();
}

class Descriptor {
public:
    explicit Descriptor(int fd) : fd_(fd) {}
    ~Descriptor() { if (fd_ >= 0) ::close(fd_); }
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    int get() const { return fd_; }
    void close() {
        const auto fd = std::exchange(fd_,-1);
        if (::close(fd) != 0) throw std::system_error(errno,std::generic_category(),"Close checkpoint");
    }
private:
    int fd_;
};

}

DraftCheckpoint readDraftCheckpoint(std::string_view bytes) {
    if (bytes.size() > ManifestLimit) throw ForgeError(ErrorKind::Recipe,"Checkpoint exceeds 1 MiB");
    std::vector<std::unordered_set<std::string>> keys;
    const auto value = json::parse(bytes,[&](int depth, json::parse_event_t event, const json& node) {
        if (depth > 128) throw ForgeError(ErrorKind::Recipe,"Checkpoint is nested too deeply");
        if (event == json::parse_event_t::object_start) keys.emplace_back();
        if (event == json::parse_event_t::object_end) keys.pop_back();
        if (event == json::parse_event_t::key && !keys.back().insert(node.get<std::string>()).second) {
            throw ForgeError(ErrorKind::Recipe,"Duplicate checkpoint property");
        }
        return true;
    });
    if (!value.is_object() || value.value("format","") != "eldoria.draft_checkpoint" ||
        value.value("validation","") != "valid") {
        throw ForgeError(ErrorKind::Recipe,"Expected a complete validated draft checkpoint");
    }
    const auto version = getUnsigned<int>(value,"version",2);
    if (version == 0) throw ForgeError(ErrorKind::Recipe,"Unsupported checkpoint version");
    constexpr std::array Fields{"format","version","workspace","base_revision","generation","region","plane",
        "summary","validation","camera_view"};
    constexpr std::array RecipeFields{"recipe_sha256","recipe"};
    constexpr std::array PlanFields{"plan_sha256","plan","candidate_revision","project","cache"};
    for (auto item = value.begin(); item != value.end(); ++item) {
        const bool specific = version == 1 ? (std::ranges::find(RecipeFields,item.key()) != RecipeFields.end())
                                           : (std::ranges::find(PlanFields,item.key()) != PlanFields.end());
        if (std::ranges::find(Fields,item.key()) == Fields.end() && !specific) {
            throw ForgeError(ErrorKind::Recipe,"Unknown checkpoint field: "+item.key());
        }
    }
    DraftCheckpoint output{value.at("workspace").get<std::string>(),value.at("base_revision").get<std::string>(),
        getUnsigned<std::uint64_t>(value,"generation",std::numeric_limits<std::uint64_t>::max()),
        getUnsigned<std::uint16_t>(value,"region",65535),getUnsigned<int>(value,"plane",3),
        value.at("summary").get<std::string>(),{},{},{}};
    if (version == 1) {
        output.recipe = CommandReader{}.read(value.at("recipe").dump());
        if (value.at("recipe_sha256") != contentFingerprint(CommandWriter{}.write(output.recipe))) {
            throw ForgeError(ErrorKind::Recipe,"Checkpoint recipe fingerprint mismatch");
        }
    } else {
        const auto plan = PublicationPlan::readSelfContained(value.at("plan").dump());
        if (value.at("plan_sha256") != contentFingerprint(plan.document())) {
            throw ForgeError(ErrorKind::Recipe,"Checkpoint plan fingerprint mismatch");
        }
        output.plan = PlanCheckpoint{value.at("project").get<std::string>(),value.at("cache").get<std::string>(),
            std::string(plan.document()),value.at("candidate_revision").get<std::string>()};
    }
    if (value.contains("camera_view")) {
        const auto view = value.at("camera_view").get<std::string>();
        const auto found = std::ranges::find(CameraViews,view);
        if (found == CameraViews.end()) throw ForgeError(ErrorKind::Recipe,"Unknown checkpoint camera");
        output.cameraView = static_cast<CaptureView>(found-CameraViews.begin());
    }
    validatePayload(output);
    return output;
}

std::string writeDraftCheckpoint(const DraftCheckpoint& checkpoint) {
    validatePayload(checkpoint);
    json value{{"format","eldoria.draft_checkpoint"},{"version",checkpoint.plan ? 2 : 1},
        {"workspace",checkpoint.workspace},{"base_revision",checkpoint.baseRevision},
        {"generation",checkpoint.generation},{"region",checkpoint.region},{"plane",checkpoint.plane},
        {"summary",checkpoint.summary},{"validation","valid"}};
    if (checkpoint.plan) {
        const auto plan = PublicationPlan::readSelfContained(checkpoint.plan->document);
        value.update(json{{"plan_sha256",contentFingerprint(plan.document())},{"plan",json::parse(plan.document())},
            {"candidate_revision",checkpoint.plan->candidateRevision},{"project",checkpoint.plan->project.string()},
            {"cache",checkpoint.plan->cache.string()}});
    } else {
        const auto recipe = CommandWriter{}.write(checkpoint.recipe);
        value.update(json{{"recipe_sha256",contentFingerprint(recipe)},{"recipe",json::parse(recipe)}});
    }
    if (checkpoint.cameraView) value["camera_view"] = CameraViews.at(static_cast<std::size_t>(*checkpoint.cameraView));
    auto output = value.dump(2)+"\n";
    if (output.size() > ManifestLimit) throw ForgeError(ErrorKind::Recipe,"Checkpoint exceeds 1 MiB");
    return output;
}

std::string loadDraftCheckpointFile(const std::filesystem::path& path) {
    const Descriptor file(::open(path.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK));
    if (file.get() < 0) throw std::system_error(errno,std::generic_category(),"Open checkpoint");
    struct stat before{}, after{};
    if (::fstat(file.get(),&before) != 0 || !S_ISREG(before.st_mode) || before.st_size < 0 || before.st_size > ManifestLimit) {
        throw ForgeError(ErrorKind::Recipe,"Checkpoint is not a regular file of at most 1 MiB");
    }
    std::string result(static_cast<std::size_t>(before.st_size),'\0');
    std::size_t consumed = 0;
    while (consumed < result.size()) {
        const auto count = ::read(file.get(),result.data()+consumed,result.size()-consumed);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) throw ForgeError(ErrorKind::Recipe,"Checkpoint is incomplete");
        consumed += count;
    }
    if (::fstat(file.get(),&after) != 0 || before.st_size != after.st_size ||
        before.st_mtim.tv_sec != after.st_mtim.tv_sec || before.st_mtim.tv_nsec != after.st_mtim.tv_nsec) {
        throw ForgeError(ErrorKind::Recipe,"Checkpoint changed while it was read");
    }
    return result;
}

void saveDraftCheckpoint(const std::filesystem::path& path, const DraftCheckpoint& checkpoint) {
    if (path.extension() != ".json") throw ForgeError(ErrorKind::Recipe,"Checkpoint output must use a .json filename");
    const auto bytes = writeDraftCheckpoint(checkpoint);
    std::string pattern = path.string()+".XXXXXX";
    Descriptor file(::mkstemp(pattern.data()));
    if (file.get() < 0) throw std::system_error(errno,std::generic_category(),"Create checkpoint");
    try {
        std::size_t written = 0;
        while (written < bytes.size()) {
            const auto count = ::write(file.get(),bytes.data()+written,bytes.size()-written);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) throw std::system_error(errno ? errno : EIO,std::generic_category(),"Write checkpoint");
            written += count;
        }
        file.close();
        std::filesystem::rename(pattern,path);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(pattern,ignored);
        throw;
    }
}

PublicationResult resolvePlanCheckpoint(DraftCheckpoint& checkpoint) {
    if (!checkpoint.plan) throw ForgeError(ErrorKind::Target,"Checkpoint requires a publication plan");
    const auto& path = checkpoint.plan->cache;
    const auto plan = PublicationPlan::readSelfContained(checkpoint.plan->document);
    const auto resolved = plan.inspect(cache::Cache(path),[&](const cache::Cache& cold, const PublicationResult& result) {
        const WorldInspection inspection(cold,checkpointRecipe(checkpoint.region,result));
        worldCaptureScene(cold,inspection,checkpoint.region,checkpoint.plane,result.publishedSnapshot);
    },checkpoint.baseRevision);
    checkpoint.plan->candidateRevision = resolved.publishedSnapshot;
    validatePayload(checkpoint);
    return resolved;
}

void inspectDraftCheckpoint(const std::filesystem::path& path, const DraftCheckpoint& checkpoint,
    const std::function<void(const cache::Cache&, const CommandSequence&, std::string_view)>& inspect) {
    validatePayload(checkpoint);
    if (checkpoint.plan && std::filesystem::canonical(path) != checkpoint.plan->cache) {
        throw ForgeError(ErrorKind::Conflict,"Checkpoint belongs to a different selected cache");
    }
    if (cacheFingerprint(path) != checkpoint.baseRevision) {
        throw ForgeError(ErrorKind::Conflict,"Checkpoint source revision does not match the selected cache");
    }
    const cache::Cache cache(path);
    if (checkpoint.plan) {
        const auto plan = PublicationPlan::readSelfContained(checkpoint.plan->document);
        plan.inspect(cache,[&](const cache::Cache& cold, const PublicationResult& result) {
            if (result.publishedSnapshot != checkpoint.plan->candidateRevision) {
                throw ForgeError(ErrorKind::Conflict,"Checkpoint candidate revision differs from the resolved plan");
            }
            inspect(cold,checkpointRecipe(checkpoint.region,result),result.publishedSnapshot);
        },checkpoint.baseRevision);
    } else {
        inspect(cache,checkpoint.recipe,checkpoint.baseRevision+":"+recipeFingerprint(checkpoint.recipe));
    }
    if (cacheFingerprint(path) != checkpoint.baseRevision) {
        throw ForgeError(ErrorKind::Conflict,"Checkpoint source changed during scene preparation");
    }
}

CaptureScene prepareDraftCheckpoint(const std::filesystem::path& path, const DraftCheckpoint& checkpoint) {
    CaptureScene scene;
    inspectDraftCheckpoint(path,checkpoint,[&](const cache::Cache& cache, const CommandSequence& recipe,
                                              std::string_view revision) {
        const WorldInspection inspection(cache,recipe);
        scene = worldCaptureScene(cache,inspection,checkpoint.region,checkpoint.plane,std::string(revision));
    });
    return scene;
}

}
