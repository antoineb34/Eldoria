#pragma once

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <span>
#include <stdexcept>
#include <system_error>

#include <fcntl.h>
#include <unistd.h>

namespace eld::elforge {

inline void writeNewBinaryFile(
    const std::filesystem::path& path,
    std::span<const std::uint8_t> bytes) {

    if (path.empty())
        throw std::invalid_argument("Choose an output file");

    const int fd = ::open(
        path.c_str(),
        O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
        0600);

    if (fd < 0)
        throw std::system_error(
            errno, std::generic_category(),
            "Cannot create export file");

    while (!bytes.empty()) {
        const auto count = std::min(
            bytes.size(),
            static_cast<std::size_t>(
                std::numeric_limits<ssize_t>::max()));

        const auto written =
            ::write(fd, bytes.data(), count);

        if (written < 0 && errno == EINTR)
            continue;

        if (written <= 0) {
            const int error = written < 0 ? errno : EIO;
            ::close(fd);

            throw std::system_error(
                error, std::generic_category(),
                "Export write failed; output may be incomplete");
        }

        bytes = bytes.subspan(
            static_cast<std::size_t>(written));
    }

    if (::close(fd) != 0)
        throw std::system_error(
            errno, std::generic_category(),
            "Export close failed");
}

}
