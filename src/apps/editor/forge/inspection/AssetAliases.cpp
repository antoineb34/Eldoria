#include "inspection/AssetAliases.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <system_error>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <nlohmann/json.hpp>

#include "archive/ArchiveReader.h"
#include "cache/Cache.h"
#include "image/title/TitleArchive.h"
#include "session/Validation.h"

namespace eld::forge {
namespace {
namespace fs = std::filesystem;
using Aliases = std::map<std::string,std::string>;
constexpr std::size_t MaxCatalogBytes = 64 * 1024 * 1024;

[[noreturn]] void ioError(const char* operation) {
    throw std::system_error(errno,std::generic_category(),operation);
}

void validateText(const std::string& text, std::size_t limit) {
    if (text.empty() || text.size() > limit ||
        std::ranges::any_of(text, [](unsigned char c) { return c < 32 || c == 127; }))
        throw ForgeError(ErrorKind::Recipe, "Expected one nonempty line up to " + std::to_string(limit) + " bytes");
    // Preserve UTF-8 verbatim, and reject input that the CLI could not return.
    try {
        static_cast<void>(nlohmann::json(text).dump());
    } catch (const nlohmann::json::type_error&) {
        throw ForgeError(ErrorKind::Recipe,"Asset keys and aliases require valid UTF-8");
    }
}

Aliases load(const fs::path& path) {
    std::ifstream input(path);
    if (!input) throw ForgeError(ErrorKind::Operation,"Cannot read asset catalog");
    Aliases result;
    for (;;) {
        input >> std::ws;
        if (input.eof() && !input.bad()) return result;
        std::string key, name;
        if (!(input >> std::quoted(key) >> std::quoted(name)))
            throw ForgeError(ErrorKind::Operation,"Invalid or truncated asset catalog");
        validateText(key,1024);
        validateText(name,255);
        if (!result.emplace(std::move(key),std::move(name)).second)
            throw ForgeError(ErrorKind::Operation,"Duplicate asset key in catalog");
    }
}

struct Descriptor {
    explicit Descriptor(int file) : fd(file) {}
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    ~Descriptor() { if (fd >= 0) ::close(fd); }
    int fd;
};

void store(const fs::path& path, const Aliases& entries) {
    std::ostringstream output;
    for (const auto& [key,name] : entries) output << std::quoted(key) << ' ' << std::quoted(name) << '\n';
    if (!output || output.view().size() > MaxCatalogBytes)
        throw ForgeError(ErrorKind::Operation,"Cannot encode asset catalog within its size limit");

    auto temp = path.string()+".tmp.XXXXXX";
    Descriptor file(::mkstemp(temp.data()));
    if (file.fd < 0) ioError("Cannot stage asset catalog");
    try {
        auto data = output.view();
        while (!data.empty()) {
            const auto count = ::write(file.fd,data.data(),data.size());
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) ioError("Cannot write asset catalog");
            data.remove_prefix(static_cast<std::size_t>(count));
        }
        if (::fsync(file.fd)) ioError("Cannot sync asset catalog");
        fs::rename(temp,path);
    } catch (...) {
        ::unlink(temp.c_str());
        throw;
    }
}

} // namespace

std::string assetCatalogKey(const cache::Cache& cache, std::string_view family, std::uint16_t id) {
    // Keep the existing native keys, including sprite groups with only one frame.
    static constexpr std::pair<std::string_view,std::string_view> paths[]{
        {"model","1/file"}, {"frame_set","2/file"}, {"midi","3/midi"}, {"region","4/region"},
        {"font","0/archive/1/file"}, {"title_sprite","0/archive/1/sprite"},
        {"media_sprite","0/archive/4/sprite"}, {"widget","0/archive/3/interfaces"},
        {"texture","0/archive/6/texture"},
        {"floor","0/archive/2/definitions/flo"}, {"identity_kit","0/archive/2/definitions/idk"},
        {"item","0/archive/2/definitions/obj"}, {"location","0/archive/2/definitions/loc"},
        {"message","0/archive/2/definitions/mes"}, {"message_animation","0/archive/2/definitions/mesanim"},
        {"npc","0/archive/2/definitions/npc"}, {"parameter","0/archive/2/definitions/param"},
        {"sequence","0/archive/2/definitions/seq"}, {"spot_animation","0/archive/2/definitions/spotanim"},
        {"varbit","0/archive/2/definitions/varbit"}, {"varp","0/archive/2/definitions/varp"}
    };
    if (family == "title_background" && id == 0) {
        const auto title = archive::ArchiveReader{}.read(cache.open(cache::IndexId::Config),assets::image::TitleArchiveId);
        return "index/0/archive/1/file/" + std::to_string(title.get(assets::image::TitleJpegName).id);
    }
    for (const auto& [name,path] : paths)
        if (family == name) return "index/" + std::string(path) + "/" + std::to_string(id);
    return {};
}

fs::path AssetAliases::pathFor(const fs::path& cache) {
    // Preserve the source cache spelling, including a named symlink. An
    // optional trailing slash must never put editor metadata inside the cache.
    auto source = fs::absolute(cache).lexically_normal();
    if (!source.has_filename()) source = source.parent_path();
    if (!source.has_filename()) throw ForgeError(ErrorKind::Target,"Expected a named source cache directory");
    return source += ".asset-catalog.txt";
}

std::optional<AssetAliases::Stamp> AssetAliases::stamp(const fs::path& path) {
    struct stat info{};
    if (::lstat(path.c_str(),&info) != 0) {
        if (errno == ENOENT) return {};
        ioError("Cannot open asset catalog");
    }
    if (!S_ISREG(info.st_mode) || info.st_size < 0 || std::uintmax_t(info.st_size) > MaxCatalogBytes)
        throw ForgeError(ErrorKind::Target,"Expected a regular asset catalog of at most 64 MiB");
    return Stamp{info.st_dev,info.st_ino,std::uintmax_t(info.st_size),info.st_mtim.tv_sec,info.st_mtim.tv_nsec};
}

void AssetAliases::open(const fs::path& path) {
    const auto current = stamp(path);
    if (path_ == path && current == stamp_) return;
    auto loaded = current ? load(path) : Aliases{};
    path_ = path;
    stamp_ = current;
    aliases_.swap(loaded);
}

std::string AssetAliases::alias(const std::string& key) const {
    const auto found = aliases_.find(key);
    return found == aliases_.end() ? "" : found->second;
}

bool AssetAliases::rename(const std::string& key, const std::string& value,
                          std::optional<std::string_view> expected) {
    if (path_.empty()) throw ForgeError(ErrorKind::Target,"Open an asset catalog first");
    validateText(key,1024);
    if (!value.empty()) validateText(value,255);

    // The catalog inode changes at each atomic rename. Keep the lock on a
    // stable sibling, then re-read before merging this one edit.
    const auto lock = path_.string()+".lock";
    Descriptor lease(::open(lock.c_str(),O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600));
    if (lease.fd < 0) ioError("Cannot open asset catalog lock");
    while (::flock(lease.fd,LOCK_EX) != 0)
        if (errno != EINTR) ioError("Cannot lock asset catalog");
    open(path_);
    const auto previous = alias(key);
    if (expected && previous != *expected)
        throw ForgeError(ErrorKind::Conflict,"Alias changed in another editor. Review the current name and retry.");
    if (previous == value) return false;
    auto updated = aliases_;
    if (value.empty()) updated.erase(key);
    else updated[key] = value;
    store(path_,updated);
    stamp_ = stamp(path_);
    aliases_.swap(updated);
    return true;
}

std::string AssetAliases::normalize(std::string text) {
    for (char& c : text) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return text;
}

} // namespace eld::forge
