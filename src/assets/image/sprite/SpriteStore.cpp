#include "image/sprite/SpriteStore.h"

#include <algorithm>
#include <array>
#include <numeric>
#include <ranges>
#include <stdexcept>
#include <string>
#include <utility>

#include "archive/ArchiveHashes.h"
#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "image/IndexedImageDecoder.h"
#include "image/IndexedImageEncoder.h"

namespace eld::assets::image {
namespace {

constexpr auto IndexName = "index.dat";

}

SpriteStore::SpriteStore(const cache::Cache& cache, SpriteArchive category)
    : category_(category), config_(cache.open(cache::IndexId::Config)) {
    archive();
}

const archive::Archive& SpriteStore::archive() const {
    if (!archive_) {
        archive_.emplace(archive::ArchiveReader{}.read(config_, static_cast<std::uint16_t>(category_)));
    }
    return *archive_;
}

bool SpriteStore::isSpriteMember(std::uint32_t hash) const {
    using archive::hashName;
    constexpr std::array titleNonSprites{
        hashName("title.dat"), hashName("p11_full.dat"), hashName("p12_full.dat"),
        hashName("b12_full.dat"), hashName("q8_full.dat")
    };
    return hash != hashName(IndexName) &&
        (category_ != SpriteArchive::Title || std::ranges::find(titleNonSprites, hash) == titleNonSprites.end());
}

std::shared_ptr<const SpriteGroup> SpriteStore::find(const archive::ArchiveFile* member,
                                                     std::uint16_t frameId) const {
    if (!member || !isSpriteMember(member->nameHash)) {
        return {};
    }
    const auto* index = archive().find(IndexName);
    if (!index) {
        return {};
    }
    auto group = groups_.find(member->id);
    if (group == groups_.end()) {
        auto image = IndexedImageDecoder{}.decode(member->payload, index->payload);
        group = groups_.emplace(member->id, std::make_shared<const SpriteGroup>(SpriteGroup{std::move(image)})).first;
    }
    return frameId < group->second->indexed.frames.size() ? group->second : nullptr;
}

std::shared_ptr<const SpriteGroup> SpriteStore::read(std::string_view groupName) const {
    if (auto group = find(groupName)) {
        return group;
    }
    throw std::out_of_range("Sprite group does not exist: " + std::string(groupName));
}

std::shared_ptr<const SpriteGroup> SpriteStore::read(std::uint16_t memberId) const {
    if (auto group = find(memberId)) return group;
    throw std::out_of_range("Sprite archive member does not exist: " + std::to_string(memberId));
}

std::vector<SpriteMember> SpriteStore::list() const {
    std::lock_guard lock(mutex_);
    std::vector<SpriteMember> members;
    for (const auto& file : archive().list()) {
        if (isSpriteMember(file.nameHash)) members.push_back({file.id, file.nameHash});
    }
    return members;
}

std::size_t SpriteStore::count() const { return list().size(); }

bool SpriteStore::contains(std::uint16_t memberId, std::uint16_t frameId) const {
    return static_cast<bool>(find(memberId, frameId));
}

std::shared_ptr<const SpriteGroup> SpriteStore::find(std::string_view groupName, std::uint16_t frameId) const {
    std::lock_guard lock(mutex_);
    return find(archive().find(groupName), frameId);
}

std::shared_ptr<const SpriteGroup> SpriteStore::find(std::uint16_t memberId, std::uint16_t frameId) const {
    std::lock_guard lock(mutex_);
    return find(archive().find(memberId), frameId);
}

bool SpriteStore::contains(std::string_view groupName, std::uint16_t frameId) const {
    return static_cast<bool>(find(groupName, frameId));
}

std::size_t SpriteStore::countFrames(std::string_view groupName) const {
    const auto group = find(groupName);
    return group ? group->indexed.frames.size() : 0;
}

std::vector<std::uint16_t> SpriteStore::listFrameIds(std::uint16_t memberId) const {
    const auto group = find(memberId);
    if (!group) {
        return {};
    }
    std::vector<std::uint16_t> ids(group->indexed.frames.size());
    std::iota(ids.begin(), ids.end(), 0);
    return ids;
}

std::uint16_t SpriteStore::create(std::string_view groupName, const SpriteGroup& group) {
    if (groupName.size() <= 4 || !groupName.ends_with(".dat")) {
        throw std::invalid_argument("Sprite group name must end in .dat");
    }
    const auto hash = archive::hashName(groupName);
    std::lock_guard lock(mutex_);
    const auto file = config_.get(static_cast<std::uint16_t>(category_));
    const auto source = archive::ArchiveReader{}.read(file);
    if (!isSpriteMember(hash) || source.contains(groupName)) {
        throw std::invalid_argument("Sprite group name is reserved or already present");
    }
    return publish(group, nullptr, hash, file, source);
}

void SpriteStore::update(std::uint16_t memberId, const SpriteGroup& group, const SpriteGroup* expected) {
    std::lock_guard lock(mutex_);
    const auto file = config_.get(static_cast<std::uint16_t>(category_));
    const auto source = archive::ArchiveReader{}.read(file);
    const auto& member = source.get(memberId);
    if (!isSpriteMember(member.nameHash)) {
        throw std::invalid_argument("Archive member is not an indexed sprite group");
    }
    if (expected && IndexedImageDecoder{}.decode(member.payload, source.get(IndexName).payload) != expected->indexed) {
        throw cache::WriteConflict();
    }
    publish(group, &member, member.nameHash, file, source);
}

void SpriteStore::refresh() const {
    std::lock_guard lock(mutex_);
    auto fresh = archive::ArchiveReader{}.read(config_, static_cast<std::uint16_t>(category_));
    if (!archive_ || fresh.payload() != archive_->payload()) {
        groups_.clear();
        archive_.emplace(std::move(fresh));
    }
}

std::uint16_t SpriteStore::publish(const SpriteGroup& group, const archive::ArchiveFile* previous,
                                   std::uint32_t hash, const cache::File& file, const archive::Archive& source) {
    const auto& index = source.get(IndexName);
    const auto previousData = previous ? std::optional{std::span(previous->payload)} : std::nullopt;
    auto encoded = IndexedImageEncoder{}.encode(group.indexed, index.payload, previousData);

    archive::ArchiveWriter writer(source);
    if (encoded.index != index.payload) {
        writer.replace(index.id, std::move(encoded.index));
    }
    std::uint16_t memberId;
    if (previous) {
        memberId = previous->id;
        writer.replace(memberId, std::move(encoded.data));
    } else {
        const auto reversed = source.list() | std::views::reverse;
        const auto reference = std::ranges::find_if(reversed, [this](const auto& member) {
            return isSpriteMember(member.nameHash);
        });
        const bool compress = reference != reversed.end() && reference->compressed();
        memberId = writer.add({hash, std::move(encoded.data), compress});
    }
    auto candidate = writer.serializePreservingMembers(source, archive::ArchiveReplacementCompression::Preserve);
    const archive::ArchiveReader reader;
    const IndexedImageDecoder decoder;
    {
        const auto checked = reader.read(candidate);
        if (decoder.decode(checked.get(memberId).payload, checked.get(IndexName).payload) != group.indexed) {
            throw std::runtime_error("Sprite archive candidate differs from authored data");
        }
    }

    const auto compression = reader.wrapperCompression(file);
    try {
        auto saved = reader.read(config_.replace(file, {std::move(candidate), compression}));
        if (decoder.decode(saved.get(memberId).payload, saved.get(IndexName).payload) != group.indexed) {
            throw std::runtime_error("Published sprite group differs from authored data");
        }
        archive_.emplace(std::move(saved));
        groups_.clear();
    } catch (...) {
        archive_.reset();
        groups_.clear();
        throw;
    }
    return memberId;
}

}
