#pragma once

#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <vector>

#include "archive/Archive.h"
#include "cache/Cache.h"
#include "image/sprite/SpriteGroup.h"

namespace eld::assets::image {

enum class SpriteArchive : std::uint16_t {
    Title = 1,
    Media = 4
};

class SpriteStore {
public:
    SpriteStore(const cache::Cache& cache, SpriteArchive archive);

    std::shared_ptr<const SpriteGroup> get(std::string_view groupName) const;
    std::shared_ptr<const SpriteGroup> find(std::string_view groupName, std::uint16_t frameId = 0) const;
    std::shared_ptr<const SpriteGroup> find(std::uint16_t memberId, std::uint16_t frameId = 0) const;

    bool contains(std::string_view groupName, std::uint16_t frameId = 0) const;
    std::vector<std::uint16_t> listFrameIds(std::uint16_t memberId) const;
    std::size_t countFrames(std::string_view groupName) const;

    std::uint16_t create(std::string_view groupName, const SpriteGroup& group);
    void update(std::uint16_t memberId, const SpriteGroup& group);

private:
    const archive::Archive& archive() const;
    bool isSpriteMember(std::uint32_t hash) const;
    std::shared_ptr<const SpriteGroup> find(const archive::ArchiveFile* member, std::uint16_t frameId) const;
    void publish(const SpriteGroup& group, std::optional<std::uint16_t> replaceId,
                 std::uint32_t hash, const archive::Archive& source);

    const SpriteArchive category_;
    cache::Store config_;
    mutable std::mutex mutex_;
    mutable std::optional<archive::Archive> archive_;
    mutable std::map<std::uint16_t, std::shared_ptr<const SpriteGroup>> groups_;
};

}
