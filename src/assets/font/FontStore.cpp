#include "font/FontStore.h"

#include "archive/ArchiveReader.h"
#include "font/FontDecoder.h"
#include "image/title/TitleArchive.h"

#include <stdexcept>
#include <string>

namespace eld::font {
using namespace assets::image;

FontStore::FontStore(const cache::Cache& cache)
    : config_(cache.open(cache::IndexId::Config)),
      archive_(archive::ArchiveReader{}.read(config_, TitleArchiveId)) {}

std::shared_ptr<const BitmapFont> FontStore::findMember(const archive::ArchiveFile* member) const {
    if (!member || !isTitleFont(member->nameHash)) return {};
    if (const auto cached = fonts_.find(member->id); cached != fonts_.end()) return cached->second;

    try {
        auto font = FontDecoder{}.decode(member->payload, archive_.get(TitleIndexName).payload);
        return fonts_.emplace(member->id, std::make_shared<const BitmapFont>(std::move(font))).first->second;
    } catch (const std::exception& error) {
        throw std::runtime_error("Failed to decode font " + std::to_string(member->id) + ": " + error.what());
    }
}

std::shared_ptr<const BitmapFont> FontStore::read(std::uint16_t id) const {
    if (auto font = find(id)) return font;
    throw std::out_of_range("Font member " + std::to_string(id) + " does not exist");
}

std::shared_ptr<const BitmapFont> FontStore::read(std::string_view name) const {
    std::lock_guard lock(mutex_);
    if (auto font = findMember(archive_.find(name))) return font;
    throw std::out_of_range("Font member " + std::string(name) + " does not exist");
}

std::shared_ptr<const BitmapFont> FontStore::find(std::uint16_t id) const {
    std::lock_guard lock(mutex_);
    return findMember(archive_.find(id));
}

std::vector<std::uint16_t> FontStore::listIds() const {
    std::lock_guard lock(mutex_);
    std::vector<std::uint16_t> ids;
    for (const auto& member : archive_.list()) {
        if (isTitleFont(member.nameHash)) ids.push_back(member.id);
    }
    return ids;
}

std::string_view FontStore::name(std::uint16_t id) const {
    std::lock_guard lock(mutex_);
    if (const auto* member = archive_.find(id)) {
        for (const auto name : TitleFontNames)
            if (archive::hashName(name) == member->nameHash) return name;
    }
    throw std::out_of_range("Font member " + std::to_string(id) + " does not exist");
}

bool FontStore::contains(std::uint16_t id) const {
    std::lock_guard lock(mutex_);
    const auto* member = archive_.find(id);
    return member && isTitleFont(member->nameHash);
}

std::size_t FontStore::count() const { return listIds().size(); }

void FontStore::refresh() {
    std::lock_guard lock(mutex_);
    auto archive = archive::ArchiveReader{}.read(config_, TitleArchiveId);
    if (archive.payload() == archive_.payload()) return;
    archive_ = std::move(archive);
    fonts_.clear();
}

}
