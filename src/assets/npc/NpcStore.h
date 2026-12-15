#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "archive/Archive.h"
#include "cache/Cache.h"
#include "content/definition/DefinitionIndex.h"
#include "npc/NpcData.h"
#include "npc/NpcDecoder.h"

namespace eld::npc {

class NpcStore {
public:
  explicit NpcStore(const eld::cache::Cache &cache);
  explicit NpcStore(std::shared_ptr<const eld::archive::Archive> archive);

  std::shared_ptr<const NpcData> data(std::uint16_t id) const;

  std::shared_ptr<const NpcData> find(std::uint16_t id) const;

  std::vector<std::uint16_t> listIds() const;

  bool contains(std::uint16_t id) const;

  std::size_t count() const;

private:
  NpcData loadData(std::uint16_t id) const;

  // Both helpers are called with cacheMutex_ held.
  std::shared_ptr<const NpcData> cachedDefinition(std::uint16_t id) const;

  const eld::definition::DefinitionIndex &definitionIndex() const;

  static constexpr auto Index = eld::cache::IndexId::Config;

  static constexpr std::uint16_t ArchiveId = 2;

  static constexpr std::string_view DataFile = "npc.dat";

  static constexpr std::string_view IndexFile = "npc.idx";

  std::shared_ptr<const eld::archive::Archive> archive_;
  NpcDecoder decoder_;

  mutable std::mutex cacheMutex_;
  mutable std::optional<eld::definition::DefinitionIndex> definitionIndex_;
  mutable std::unordered_map<std::uint16_t, std::shared_ptr<const NpcData>> dataCache_;
};

} // namespace eld::npc
