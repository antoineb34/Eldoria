#include "../../../../diagnostics/Profile.h"

#include "live/LiveSocket.h"

#include <algorithm>
#include <array>
#include <span>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <system_error>
#include <utility>

#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/file.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <fcntl.h>
#include <unistd.h>

namespace eld::forge {
namespace fs = std::filesystem;
namespace {

constexpr std::size_t MaxFrame = 24 * 1024 * 1024;

[[noreturn]] void ioError(const char* message) {
    throw std::system_error(errno, std::generic_category(), message);
}

sockaddr_un address(const fs::path& path) {
    sockaddr_un result{};
    result.sun_family = AF_UNIX;
    if (path.empty() || path.string().size() >= sizeof(result.sun_path)) {
        throw std::invalid_argument("Forge socket path exceeds the Unix socket path limit");
    }
    std::memcpy(result.sun_path, path.c_str(), path.string().size() + 1);
    return result;
}

live::Descriptor makeSocket() {
    live::Descriptor socket(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
    if (socket.get() == -1) ioError("Open Forge socket");
    return socket;
}

live::Descriptor socketLock(const fs::path& path) {
    live::requirePrivateDirectory(fs::absolute(path).parent_path());
    auto filename = path;
    filename += ".lock";
    live::Descriptor lock(::open(filename.c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600));
    if (lock.get() == -1 || ::flock(lock.get(), LOCK_EX | LOCK_NB) == -1) ioError("Lock Forge socket");
    return lock;
}

void timeout(int socket, std::chrono::milliseconds limit = std::chrono::seconds(40)) {
    const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(limit);
    const auto remainder = std::chrono::duration_cast<std::chrono::microseconds>(limit - seconds);
    const timeval duration{seconds.count(), remainder.count()};
    if (::setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &duration, sizeof(duration)) == -1 ||
        ::setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, &duration, sizeof(duration)) == -1) {
        ioError("Set Forge socket timeout");
    }
}

void readBytes(int socket, void* data, std::size_t size) {
    auto* next = static_cast<char*>(data);
    while (size != 0) {
        const auto received = ::recv(socket, next, size, 0);
        if (received == 0) throw std::runtime_error("Forge connection closed before the message was complete");
        if (received < 0 && errno == EINTR) continue;
        if (received < 0) ioError("Read Forge socket");
        next += received;
        size -= static_cast<std::size_t>(received);
    }
}

void writeBytes(int socket, const void* data, std::size_t size) {
    auto* next = static_cast<const char*>(data);
    while (size != 0) {
        const auto written = ::send(socket, next, size, MSG_NOSIGNAL);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) ioError("Write Forge socket");
        next += written;
        size -= static_cast<std::size_t>(written);
    }
}

}

fs::path liveSocketPath() {
    if (const char* socket = std::getenv("ELDORIA_FORGE_SOCKET"); socket && *socket) return socket;
    if (const char* runtime = std::getenv("XDG_RUNTIME_DIR"); runtime && *runtime) {
        return fs::path(runtime) / "eldoria-forge" / "live.sock";
    }
    return fs::temp_directory_path() / ("eldoria-forge-" + std::to_string(::geteuid())) / "live.sock";
}

LiveConnection::LiveConnection(fs::path socket, std::chrono::milliseconds limit)
    : path_(std::move(socket)), timeout_(limit) {}

LiveConnection::~LiveConnection() = default;

LiveReply LiveConnection::request(const nlohmann::json& document) {
    try {
        if (!socket_) {
            auto socket = makeSocket();
            timeout(socket.get(), timeout_);
            const auto endpoint = address(path_);
            if (::connect(socket.get(), reinterpret_cast<const sockaddr*>(&endpoint), sizeof(endpoint)) == -1) {
                ioError("Connect to live Forge");
            }
            socket_ = std::make_unique<live::Descriptor>(std::move(socket));
        }
        live::send(socket_->get(), {document, {}});
        return live::receive(socket_->get());
    } catch (...) {
        socket_.reset();
        throw;
    }
}

namespace live {

Descriptor::~Descriptor() { if (value_ != -1) ::close(value_); }
Descriptor::Descriptor(Descriptor&& other) noexcept : value_(std::exchange(other.value_, -1)) {}
void Descriptor::interrupt() const noexcept { ::shutdown(value_, SHUT_RDWR); }

void requirePrivateDirectory(const fs::path& path) {
    if (::mkdir(path.c_str(), 0700) == -1 && errno != EEXIST) ioError("Create private Forge directory");
    struct stat status{};
    if (::lstat(path.c_str(), &status) == -1) ioError("Inspect private Forge directory");
    if (!S_ISDIR(status.st_mode) || status.st_uid != ::geteuid() || (status.st_mode & 077) != 0) {
        throw std::invalid_argument("Forge requires a user-owned, private directory: " + path.string());
    }
}

Listener::Listener(fs::path path) : path_(std::move(path)), lock_(socketLock(path_)), socket_(makeSocket()) {
    const auto endpoint = address(path_);
    const auto bindSocket = [&] {
        return ::bind(socket_.get(), reinterpret_cast<const sockaddr*>(&endpoint), sizeof(endpoint));
    };
    if (bindSocket() == -1) {
        if (errno != EADDRINUSE) ioError("Bind Forge socket");
        struct stat status{};
        const auto probe = makeSocket();
        if (::lstat(path_.c_str(), &status) != 0 || status.st_uid != ::geteuid() || !S_ISSOCK(status.st_mode) ||
            ::connect(probe.get(), reinterpret_cast<const sockaddr*>(&endpoint), sizeof(endpoint)) == 0 ||
            errno != ECONNREFUSED) {
            throw std::runtime_error("A Forge service or another file already owns the socket path");
        }
        if (::unlink(path_.c_str()) == -1 || bindSocket() == -1) ioError("Recover stale Forge socket");
    }
    if (::chmod(path_.c_str(), 0600) == -1 || ::listen(socket_.get(), 32) == -1) {
        const auto error = errno;
        ::unlink(path_.c_str());
        errno = error;
        ioError("Listen on Forge socket");
    }
}

Listener::~Listener() { ::unlink(path_.c_str()); }

Descriptor Listener::accept() const {
    pollfd ready{socket_.get(), POLLIN, 0};
    const auto polled = ::poll(&ready, 1, 100);
    if (polled == 0 || (polled < 0 && errno == EINTR)) return Descriptor{};
    if (polled < 0) ioError("Poll Forge listener");
    Descriptor socket(::accept4(socket_.get(), nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK));
    if (socket.get() < 0) {
        if (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK) ioError("Accept Forge client");
        return socket;
    }
    ucred credentials{};
    socklen_t length = sizeof(credentials);
    if (::getsockopt(socket.get(), SOL_SOCKET, SO_PEERCRED, &credentials, &length) != 0 ||
        credentials.uid != ::geteuid()) {
        throw std::runtime_error("Forge client must run as the service user");
    }
    const int blocking = 0;
    if (::ioctl(socket.get(), FIONBIO, &blocking) == -1) ioError("Set Forge client socket mode");
    timeout(socket.get());
    return socket;
}

LiveReply receive(int socket) {
    eld::diagnostics::Scope timing(eld::diagnostics::Stage::SocketRead);
    std::array<std::uint8_t, 8> header{};
    readBytes(socket, header.data(), header.size());
    const auto sizeAt = [&](std::size_t offset) {
        std::size_t size = 0;
        for (auto byte : std::span(header).subspan(offset, 4)) size = (size << 8) | byte;
        if (size > MaxFrame) throw std::runtime_error("Forge message exceeds the size limit");
        return size;
    };
    std::string document(sizeAt(0), '\0');
    std::vector<std::uint8_t> attachment(sizeAt(4));
    readBytes(socket, document.data(), document.size());
    readBytes(socket, attachment.data(), attachment.size());
    timing.bytes(header.size() + document.size() + attachment.size());
    auto parsed = nlohmann::json::parse(document, [](int depth, auto, auto&) {
        if (depth > 32) throw std::runtime_error("Forge message exceeds the nesting limit");
        return true;
    });
    return {std::move(parsed), std::move(attachment)};
}

void send(int socket, const LiveReply& reply) {
    eld::diagnostics::Scope timing(eld::diagnostics::Stage::SocketWrite);
    const auto document = reply.document.dump();
    std::array<std::uint8_t, 8> header{};
    const auto writeSize = [&](std::size_t offset, std::size_t size) {
        if (size > MaxFrame) throw std::runtime_error("Forge message exceeds the size limit");
        for (std::size_t i = 4; i != 0; --i) {
            header[offset + i - 1] = static_cast<std::uint8_t>(size);
            size >>= 8;
        }
    };
    timing.bytes(header.size() + document.size() + reply.attachment.size());
    writeSize(0, document.size());
    writeSize(4, reply.attachment.size());
    writeBytes(socket, header.data(), header.size());
    writeBytes(socket, document.data(), document.size());
    writeBytes(socket, reply.attachment.data(), reply.attachment.size());
}

}
}
