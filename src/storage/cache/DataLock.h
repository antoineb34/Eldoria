#pragma once

#include <cerrno>
#include <filesystem>
#include <system_error>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

namespace eld::cache {

class DataLock {
public:
    DataLock(const std::filesystem::path& path, int mode)
        : fd_(::open(path.c_str(), O_RDONLY | O_CLOEXEC)) {
        if (fd_ < 0) {
            throw std::system_error(errno, std::generic_category(), "Open cache DAT for locking");
        }
        while (::flock(fd_, mode) != 0) {
            if (errno != EINTR) {
                const int error = errno;
                ::close(fd_);
                throw std::system_error(error, std::generic_category(), "Lock cache DAT");
            }
        }
    }

    DataLock(const DataLock&) = delete;
    DataLock& operator=(const DataLock&) = delete;
    ~DataLock() { ::close(fd_); }

private:
    int fd_;
};

}
