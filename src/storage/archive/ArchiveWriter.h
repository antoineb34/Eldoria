#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace eld::archive {

class Archive;

struct ArchiveMember {
    std::uint32_t nameHash;
    std::vector<std::uint8_t> payload;
    bool compressMember = false;
};

enum class ArchiveCompression {
    None,
    WholeBzip2,
    MemberBzip2
};

enum class ArchiveReplacementCompression {
    None,
    Preserve
};

class ArchiveWriter {
public:
    ArchiveWriter() = default;
    explicit ArchiveWriter(std::vector<ArchiveMember> members);
    explicit ArchiveWriter(const Archive& archive);

    // IDs are positions in the native file table. Duplicate hashes are allowed.
    std::uint16_t add(ArchiveMember member);
    void replace(std::size_t id, std::vector<std::uint8_t> payload);
    void remove(std::size_t id);

    std::vector<std::uint8_t> serialize(
        ArchiveCompression compression = ArchiveCompression::None
    ) const;

    // Keep the stored bytes of unchanged members at their original IDs.
    std::vector<std::uint8_t> serializePreservingMembers(
        const Archive& original,
        ArchiveReplacementCompression replacements = ArchiveReplacementCompression::None
    ) const;

private:
    std::vector<std::uint8_t> serializeArchive(
        ArchiveCompression compression,
        const Archive* original,
        ArchiveReplacementCompression replacements
    ) const;

    std::vector<ArchiveMember> members_;
};

}
