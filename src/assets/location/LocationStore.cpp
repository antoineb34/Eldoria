#include "location/LocationStore.h"

#include "archive/ArchiveReader.h"

#include <exception>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace eld::location {

LocationStore::LocationStore(const eld::cache::Cache &cache)
    : LocationStore(std::make_shared<const eld::archive::Archive>(
          eld::archive::ArchiveReader{}.read(cache.open(Index), ArchiveId))) {}

LocationStore::LocationStore(std::shared_ptr<const eld::archive::Archive> archive)
    : archive_(std::move(archive)) {
  if (!archive_) {
    throw std::invalid_argument("LocationStore requires a configuration archive");
  }
}

LocationData LocationStore::loadData(std::uint16_t id) const {
  const auto &index = definitionIndex();
  const auto data = index.record(id, archive_->get(DataFile).payload);

  try {
    LocationData asset = decoder_.decode(data);

    asset.id = id;

    return asset;
  } catch (const std::exception &error) {
    throw std::runtime_error("Failed to decode location " + std::to_string(id) +
                             ": " + error.what());
  }
}

std::shared_ptr<const LocationData> LocationStore::find(std::uint16_t id) const {
  const std::lock_guard lock(cacheMutex_);
  if (id >= definitionIndex().count()) {
    return {};
  }
  return cachedDefinition(id);
}

std::vector<std::uint16_t> LocationStore::listIds() const {
  const auto assetCount = count();

  std::vector<std::uint16_t> ids;

  ids.reserve(assetCount);

  for (std::uint16_t id = 0; id < assetCount; ++id) {
    ids.push_back(id);
  }

  return ids;
}

bool LocationStore::contains(std::uint16_t id) const { return id < count(); }

std::size_t LocationStore::count() const {
  const std::lock_guard lock(cacheMutex_);
  return definitionIndex().count();
}

const eld::definition::DefinitionIndex &LocationStore::definitionIndex() const {
  if (!definitionIndex_) {
    definitionIndex_.emplace(archive_->get(DataFile).payload,
                             archive_->get(IndexFile).payload, "Location");
  }
  return *definitionIndex_;
}

std::shared_ptr<const LocationData> LocationStore::data(std::uint16_t id) const {
  const std::lock_guard lock(cacheMutex_);
  return cachedDefinition(id);
}

std::shared_ptr<const LocationData> LocationStore::cachedDefinition(std::uint16_t id) const {
  const auto cached = dataCache_.find(id);

  if (cached != dataCache_.end()) {
    return cached->second;
  }

  const auto entry = dataCache_.emplace(id, std::make_shared<const LocationData>(loadData(id)));

  return entry.first->second;
}

} // namespace eld::location
