#include "capture/DraftCheckpoint.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <fcntl.h>
#include <limits>
#include <utility>
#include <system_error>
#include <unistd.h>
#include <sys/stat.h>

#include <nlohmann/json.hpp>

#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "inspection/WorldInspection.h"

namespace eld::forge {
namespace {

using nlohmann::json;
constexpr std::size_t ManifestLimit = 1024*1024;
constexpr std::array CameraViews{"front","back","left","right","top","three-quarter","iso","ground","orbit","seam"};

void validatePayload(const DraftCheckpoint& checkpoint) {
    const auto text = [](std::string_view s, std::size_t maximum) {
        return !s.empty() && s.size() <= maximum &&
            std::ranges::none_of(s,[](unsigned char c) { return c < 32 || c == 127; });
    };
    if (!checkpoint.generation || !text(checkpoint.workspace,128) || !text(checkpoint.summary,512) ||
        checkpoint.baseRevision.size() != 64 || checkpoint.baseRevision.find_first_not_of("0123456789abcdef") != std::string::npos ||
        checkpoint.plane < 0 || checkpoint.plane > 3 ||
        (checkpoint.cameraView && static_cast<std::size_t>(*checkpoint.cameraView) >= CameraViews.size())) {
        throw ForgeError(ErrorKind::Recipe,"Invalid checkpoint identity, summary, camera or plane");
    }
    const auto* target = std::get_if<WorldTarget>(&checkpoint.recipe.target);
    if (!target || std::ranges::find(target->regions,checkpoint.region) == target->regions.end()) {
        throw ForgeError(ErrorKind::Target,"Checkpoint focus must be one of its world recipe targets");
    }
    for (const auto& command : checkpoint.recipe.commands) {
        const auto* world = std::get_if<WorldCommand>(&command);
        if (!world || std::holds_alternative<ImportRegion>(*world)) {
            throw ForgeError(ErrorKind::Recipe,"Observation accepts self-contained world recipes without external reads");
        }
    }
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
    const auto value = json::parse(bytes);
    if (!value.is_object() || value.value("format","") != "eldoria.draft_checkpoint" ||
        getUnsigned<int>(value,"version",1) != 1 || value.value("validation","") != "valid") {
        throw ForgeError(ErrorKind::Recipe,"Expected a complete validated version 1 draft checkpoint");
    }
    constexpr std::array Fields{"format","version","workspace","base_revision","generation","region","plane",
        "summary","validation","recipe_sha256","recipe","camera_view"};
    for (auto item = value.begin(); item != value.end(); ++item) {
        if (std::ranges::find(Fields,item.key()) == Fields.end()) {
            throw ForgeError(ErrorKind::Recipe,"Unknown checkpoint field: "+item.key());
        }
    }
    const auto& recipe = value.at("recipe");
    const auto parsed = CommandReader{}.read(recipe.dump());
    const auto canonical = CommandWriter{}.write(parsed);
    if (value.at("recipe_sha256") != contentFingerprint(canonical)) {
        throw ForgeError(ErrorKind::Recipe,"Checkpoint recipe fingerprint mismatch");
    }
    DraftCheckpoint output{value.at("workspace").get<std::string>(),value.at("base_revision").get<std::string>(),
        getUnsigned<std::uint64_t>(value,"generation",std::numeric_limits<std::uint64_t>::max()),
        getUnsigned<std::uint16_t>(value,"region",65535),getUnsigned<int>(value,"plane",3),
        value.at("summary").get<std::string>(),parsed,{}};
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
    const auto recipe = CommandWriter{}.write(checkpoint.recipe);
    json value{{"format","eldoria.draft_checkpoint"},{"version",1},{"workspace",checkpoint.workspace},
        {"base_revision",checkpoint.baseRevision},{"generation",checkpoint.generation},{"region",checkpoint.region},
        {"plane",checkpoint.plane},{"summary",checkpoint.summary},{"validation","valid"},
        {"recipe_sha256",contentFingerprint(recipe)},{"recipe",json::parse(recipe)}};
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

CaptureScene prepareDraftCheckpoint(const std::filesystem::path& path, const DraftCheckpoint& checkpoint) {
    validatePayload(checkpoint);
    if (cacheFingerprint(path) != checkpoint.baseRevision) throw ForgeError(ErrorKind::Conflict,"Checkpoint source revision does not match the selected cache");
    const cache::Cache cache(path);
    const WorldInspection inspection(cache,checkpoint.recipe);
    auto scene = worldCaptureScene(cache,inspection,checkpoint.region,checkpoint.plane,
                                  checkpoint.baseRevision+":"+contentFingerprint(CommandWriter{}.write(checkpoint.recipe)));
    if (cacheFingerprint(path) != checkpoint.baseRevision) throw ForgeError(ErrorKind::Conflict,"Checkpoint source changed during scene preparation");
    return scene;
}

}
