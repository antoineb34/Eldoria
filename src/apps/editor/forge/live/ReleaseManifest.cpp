#include "live/ReleaseManifest.h"

#include <cerrno>
#include <nlohmann/json.hpp>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include "session/Validation.h"

namespace eld::forge::live {
namespace {
namespace fs = std::filesystem;
constexpr auto Manifest = ".forge-release.json";

Descriptor lockReview(const fs::path& project, const fs::path& source, bool create) {
    if (project.empty()) {
        if (create) throw ForgeError(ErrorKind::Target, "Prepare release requires a project directory");
        return Descriptor{};
    }
    const auto folder = fs::weakly_canonical(project);
    const auto relative = folder.lexically_relative(fs::canonical(source));
    if (relative.empty() || *relative.begin() != "..")
        throw ForgeError(ErrorKind::Conflict, "Keep release manifests outside the source cache");
    const auto file = folder / Manifest;
    Descriptor fd(::open(file.c_str(), O_WRONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK |
        (create ? O_CREAT : 0), 0640));
    if (fd.get() < 0 && !create && errno == ENOENT) return Descriptor{};
    struct stat st{}, path{};
    if (fd.get() < 0 || ::fstat(fd.get(), &st) || !S_ISREG(st.st_mode) || st.st_uid != ::geteuid() ||
        st.st_nlink != 1 || (st.st_mode & 0022) || ::flock(fd.get(), LOCK_EX | LOCK_NB) ||
        ::lstat(file.c_str(), &path) || st.st_dev != path.st_dev || st.st_ino != path.st_ino)
        throw ForgeError(ErrorKind::Conflict, "Release manifest is unavailable, unsafe or in use");
    if (::ftruncate(fd.get(), 0) || ::fsync(fd.get()))
        throw ForgeError(ErrorKind::Publication, "Could not invalidate the previous release review");
    return fd;
}
}

Descriptor invalidateRelease(const fs::path& project, const fs::path& source) {
    return lockReview(project, source, false);
}

fs::path writeRelease(const fs::path& project, const fs::path& source, const nlohmann::json& manifest) {
    const auto bytes = manifest.dump() + '\n';
    auto fd = lockReview(project, source, true);
    Descriptor directory(::open(project.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY));
    if (directory.get() < 0 || ::fchmod(fd.get(), 0640))
        throw ForgeError(ErrorKind::Publication, "Cannot set review permissions");
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const auto n = ::write(fd.get(), bytes.data()+offset, bytes.size()-offset);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) throw ForgeError(ErrorKind::Publication, "Cannot write release review");
        offset += n;
    }
    if (::fsync(fd.get()) || ::fsync(directory.get()))
        throw ForgeError(ErrorKind::Publication, "Cannot sync release review");
    return fs::canonical(project) / Manifest;
}

}
