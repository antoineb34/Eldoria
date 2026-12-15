#include "npc/NpcStore.h"

#include "archive/ArchiveReader.h"

#include <exception>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace eld::npc {

NpcStore::NpcStore(const eld::cache::Cache &cache)
    : NpcStore(std::make_shared<const eld::archive::Archive>(
          eld::archive::ArchiveReader{}.read(cache.open(Index), ArchiveId))) {}

NpcStore::NpcStore(std::shared_ptr<const eld::archive::Archive> archive)
    : archive_(std::move(archive)) {
  if (!archive_) {
    throw std::invalid_argument("NpcStore requires a configuration archive");
  }
}

NpcData NpcStore::loadData(std::uint16_t id) const {
  const auto &index = definitionIndex();
  const auto data = index.record(id, archive_->get(DataFile).payload);

  try {
    NpcData asset = decoder_.decode(data);

    asset.id = id;

    return asset;
  } catch (const std::exception &error) {
    throw std::runtime_error("Failed to decode NPC " + std::to_string(id) +
                             ": " + error.what());
  }
}

std::shared_ptr<const NpcData> NpcStore::find(std::uint16_t id) const {
  const std::lock_guard lock(cacheMutex_);
  if (id >= definitionIndex().count()) {
    return {};
  }
  return cachedDefinition(id);
}

std::vector<std::uint16_t> NpcStore::listIds() const {
  const auto assetCount = count();

  std::vector<std::uint16_t> ids;

  ids.reserve(assetCount);

  for (std::uint16_t id = 0; id < assetCount; ++id) {
    ids.push_back(id);
  }

  return ids;
}

bool NpcStore::contains(std::uint16_t id) const { return id < count(); }

std::size_t NpcStore::count() const {
  const std::lock_guard lock(cacheMutex_);
  return definitionIndex().count();
}

const eld::definition::DefinitionIndex &NpcStore::definitionIndex() const {
  if (!definitionIndex_) {
    definitionIndex_.emplace(archive_->get(DataFile).payload,
                             archive_->get(IndexFile).payload, "NPC");
  }
  return *definitionIndex_;
}

std::shared_ptr<const NpcData> NpcStore::data(std::uint16_t id) const {
  const std::lock_guard lock(cacheMutex_);
  return cachedDefinition(id);
}

std::shared_ptr<const NpcData> NpcStore::cachedDefinition(std::uint16_t id) const {
  const auto cached = dataCache_.find(id);

  if (cached != dataCache_.end()) {
    return cached->second;
  }

  const auto entry = dataCache_.emplace(id, std::make_shared<const NpcData>(loadData(id)));

  return entry.first->second;
}

} // namespace eld::npc
