#include "floor/FloorStore.h"

#include <exception>
#include <stdexcept>
#include <string>
#include <utility>

#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "content/definition/DefinitionWriter.h"
#include "floor/FloorDecoder.h"
#include "floor/FloorEncoder.h"

namespace eld::floor {
namespace {

using eld::archive::ArchiveReader;
using eld::binary::CompressionType;

CompressionType cacheWrapper(const eld::cache::File &file) {
  const auto compression = file.compression();
  if (compression != CompressionType::None) {
    // A native archive header can resemble a cache compression signature.
    // The current archive already passed the Store overload, so a failure
    // to read its stored bytes directly identifies a real cache wrapper.
    try {
      ArchiveReader{}.read(file.storedBytes());
    } catch (const eld::archive::ArchiveReadError &) {
      return compression;
    }
  }
  return CompressionType::None;
}

} // namespace

FloorStore::Tables::Tables(eld::archive::Archive source)
    : archive(std::move(source)),
      index(archive.get(DataFile).payload, archive.get(IndexFile).payload,
            "Floor") {}

FloorStore::FloorStore(const eld::cache::Cache &cache)
    : config_(cache.open(Index)),
      tables_(std::in_place, ArchiveReader{}.read(config_, ArchiveId)) {}

const FloorStore::Tables &FloorStore::tables() const {
  if (!tables_) {
    tables_.emplace(ArchiveReader{}.read(config_, ArchiveId));
  }
  return *tables_;
}

FloorData FloorStore::decode(const Tables &source, std::uint16_t id) {
  const auto record =
      source.index.record(id, source.archive.get(DataFile).payload);
  try {
    return FloorDecoder{}.decode(record);
  } catch (const std::exception &error) {
    throw std::runtime_error("Failed to decode floor " + std::to_string(id) +
                             ": " + error.what());
  }
}

const FloorData &FloorStore::data(std::uint16_t id) const {
  const auto cached = dataCache_.find(id);
  if (cached != dataCache_.end()) {
    return cached->second;
  }
  return dataCache_.emplace(id, decode(tables(), id)).first->second;
}

std::optional<FloorData> FloorStore::find(std::uint16_t id) const {
  if (!contains(id)) {
    return std::nullopt;
  }
  return data(id);
}

std::vector<std::uint16_t> FloorStore::listIds() const {
  const auto size = count();
  std::vector<std::uint16_t> ids;
  ids.reserve(size);
  for (std::uint16_t id = 0; id < size; ++id) {
    ids.push_back(id);
  }
  return ids;
}

bool FloorStore::contains(std::uint16_t id) const { return id < count(); }

std::size_t FloorStore::count() const { return tables().index.count(); }

std::uint16_t FloorStore::create(const FloorData &data) {
  return write(std::nullopt, data);
}

void FloorStore::update(std::uint16_t id, const FloorData &data) {
  write(id, data);
}

std::uint16_t FloorStore::write(std::optional<std::uint16_t> id,
                               const FloorData &data) {
  const auto record = FloorEncoder{}.encode(data);
  const ArchiveReader reader;
  const auto original = reader.read(config_, ArchiveId);
  const auto &definitionData = original.get(DataFile);
  const auto &definitionIndex = original.get(IndexFile);
  const eld::definition::DefinitionWriter definitions;
  auto edited = id ? definitions.replace(definitionData.payload,
                                         definitionIndex.payload, *id, record)
                   : definitions.append(definitionData.payload,
                                        definitionIndex.payload, record);

  eld::archive::ArchiveWriter writer(original);
  writer.replace(definitionData.id, std::move(edited.data));
  writer.replace(definitionIndex.id, std::move(edited.index));
  auto candidate = writer.serializePreservingMembers(
      original, eld::archive::ArchiveReplacementCompression::Preserve);
  const auto expected = decode(Tables(reader.read(candidate)), edited.id);
  if (expected != data) {
    throw std::runtime_error("Candidate floor differs from authored data");
  }
  const auto compression = cacheWrapper(config_.get(ArchiveId));

  // Once publication starts, a failed write or cold read must not leave a
  // stale snapshot available. The next lookup can reopen the actual cache.
  tables_.reset();
  dataCache_.clear();
  config_.update(ArchiveId, {std::move(candidate), compression});
  Tables saved(reader.read(config_, ArchiveId));
  if (decode(saved, edited.id) != expected) {
    throw std::runtime_error("Published floor differs from validated data");
  }
  tables_.emplace(std::move(saved));
  return edited.id;
}

} // namespace eld::floor
