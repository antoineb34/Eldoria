#include "Archive.h"

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string_view>
#include <utility>

#include "ArchiveHashes.h"
#include "ArchiveFormat.h"
#include "ArchiveReader.h"
#include "binary/ByteReader.h"
#include "cache/Store.h"

namespace eld::archive {

Archive::Archive(
    std::vector<std::uint8_t> payload,
    ArchiveHeader header,
    ArchiveSections sections,
    std::vector<ArchiveFile> files
)
    : payload_(std::move(payload)),
      header_(header),
      sections_(sections),
      files_(std::move(files)) {
}

Archive::Archive(const Archive& other)
    : header_(other.header_),
      sections_(other.sections_),
      files_(other.files_) {
    const std::lock_guard lock(other.payloadMutex_);
    payload_ = other.payload_;
    payloadComplete_ = other.payloadComplete_;
}

Archive& Archive::operator=(const Archive& other) {
    if (this != &other) {
        *this = Archive(other);
    }
    return *this;
}

Archive::Archive(Archive&& other) noexcept
    : payload_(std::move(other.payload_)),
      payloadComplete_(std::exchange(other.payloadComplete_, true)),
      header_(other.header_),
      sections_(other.sections_),
      files_(std::move(other.files_)) {
}

Archive& Archive::operator=(Archive&& other) noexcept {
    if (this != &other) {
        payload_ = std::move(other.payload_);
        payloadComplete_ = std::exchange(other.payloadComplete_, true);
        header_ = other.header_;
        sections_ = other.sections_;
        files_ = std::move(other.files_);
    }
    return *this;
}

void Archive::releaseDuplicatedPayload() {
    if (!sections_.fileData.present() ||
        std::any_of(files_.begin(), files_.end(), [](const ArchiveFile& file) {
            return file.compressed();
        })) {
        return;
    }

    // The original count and table suffice to rebuild a body with raw members.
    const auto dataStart = payload_.begin() + sections_.fileData.offset;
    payload_ = std::vector<std::uint8_t>(payload_.begin(), dataStart);
    payloadComplete_ = false;
}

const std::vector<std::uint8_t>&
Archive::getPayload() const {
    const std::lock_guard lock(payloadMutex_);
    if (!payloadComplete_) {
        auto payload = payload_;
        payload.reserve(sections_.fileData.end());
        for (const ArchiveFile& file : files_) {
            payload.insert(payload.end(), file.payload.begin(), file.payload.end());
        }
        payload_ = std::move(payload);
        payloadComplete_ = true;
    }
    return payload_;
}

const ArchiveHeader& Archive::getHeader() const {
    return header_;
}

const ArchiveSections& Archive::getSections() const {
    return sections_;
}

const ArchiveFile& Archive::get(
    std::uint16_t id
) const {
    const ArchiveFile* file =
        find(id);

    if (file == nullptr) {
        throw std::out_of_range(
            "Archive file does not exist"
        );
    }

    return *file;
}

const ArchiveFile& Archive::get(
    std::string_view name
) const {
    const ArchiveFile* file =
        find(name);

    if (file == nullptr) {
        throw std::out_of_range(
            "Archive file does not exist"
        );
    }

    return *file;
}

const ArchiveFile* Archive::find(
    std::uint16_t id
) const {
    for (const ArchiveFile& file : files_) {
        if (file.id == id) {
            return &file;
        }
    }

    return nullptr;
}

const ArchiveFile* Archive::find(
    std::string_view name
) const {
    const std::uint32_t nameHash =
        hashName(name);

    for (const ArchiveFile& file : files_) {
        if (file.nameHash == nameHash) {
            return &file;
        }
    }

    return nullptr;
}

const std::vector<ArchiveFile>&
Archive::list() const {
    return files_;
}

bool Archive::contains(
    std::uint16_t id
) const {
    return find(id) != nullptr;
}

bool Archive::contains(
    std::string_view name
) const {
    return find(name) != nullptr;
}

std::size_t Archive::count() const {
    return files_.size();
}


Archive load(
    const eld::cache::Store& store,
    std::uint16_t archiveId
) {
    const eld::cache::File file =
        store.get(archiveId);

    try {
        auto bytes = file.getBytes(eld::cache::CompressionState::Compressed);
        if (file.getCompressionType() != eld::binary::CompressionType::None) {
            // A native size field can look like a Gzip or Bzip2 signature.
            // Use Store's wrapper decoding for entries without a matching native header.
            eld::binary::ByteReader reader(bytes);
            if (reader.canRead(format::HeaderSize)) {
                reader.readU24();
                const auto storedSize = reader.readU24();
                if (storedSize == reader.remaining()) {
                    return ArchiveReader{}.parseOrThrow(bytes);
                }
            }
            bytes = file.getBytes();
        }
        return ArchiveReader{}.parseOrThrow(bytes);
    }
    catch (const ArchiveParseError& error) {
        throw ArchiveParseError(
            error.kind(), "Archive " + std::to_string(archiveId) + ": " + error.what()
        );
    }
}

}
