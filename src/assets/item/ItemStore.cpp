#include "item/ItemStore.h"

#include "archive/ArchiveReader.h"

#include <exception>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace eld::item {

ItemStore::ItemStore(const eld::cache::Cache &cache)
    : ItemStore(std::make_shared<const eld::archive::Archive>(
          eld::archive::ArchiveReader{}.read(cache.open(Index), ArchiveId))) {}

ItemStore::ItemStore(std::shared_ptr<const eld::archive::Archive> archive)
    : archive_(std::move(archive)) {
  if (!archive_) {
    throw std::invalid_argument("ItemStore requires a configuration archive");
  }
}

ItemData ItemStore::loadData(std::uint16_t id) const {
  const auto &index = definitionIndex();
  const auto data = index.record(id, archive_->get(DataFile).payload);

  try {
    ItemData asset = decoder_.decode(data);

    asset.id = id;

    return asset;
  } catch (const std::exception &error) {
    throw std::runtime_error("Failed to decode item " + std::to_string(id) +
                             ": " + error.what());
  }
}

std::optional<ItemData> ItemStore::find(std::uint16_t id) const {
  if (!contains(id)) {
    return std::nullopt;
  }

  return data(id);
}

std::vector<std::uint16_t> ItemStore::listIds() const {
  const auto assetCount = count();

  std::vector<std::uint16_t> ids;

  ids.reserve(assetCount);

  for (std::uint16_t id = 0; id < assetCount; ++id) {
    ids.push_back(id);
  }

  return ids;
}

bool ItemStore::contains(std::uint16_t id) const { return id < count(); }

std::size_t ItemStore::count() const { return definitionIndex().count(); }

const eld::definition::DefinitionIndex &ItemStore::definitionIndex() const {
  if (!definitionIndex_) {
    definitionIndex_.emplace(archive_->get(DataFile).payload,
                             archive_->get(IndexFile).payload, "Item");
  }
  return *definitionIndex_;
}

const ItemData &ItemStore::data(std::uint16_t id) const {
  const auto cached = dataCache_.find(id);

  if (cached != dataCache_.end()) {
    return cached->second;
  }

  const auto entry = dataCache_.emplace(id, loadData(id));

  return entry.first->second;
}

} // namespace eld::item
