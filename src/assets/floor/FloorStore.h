#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "archive/Archive.h"
#include "cache/Cache.h"
#include "content/definition/DefinitionIndex.h"
#include "floor/FloorData.h"

namespace eld::floor {

class FloorStore {
public:
  explicit FloorStore(const eld::cache::Cache &cache);

  const FloorData &data(std::uint16_t id) const;

  std::optional<FloorData> find(std::uint16_t id) const;

  std::vector<std::uint16_t> listIds() const;

  bool contains(std::uint16_t id) const;

  std::size_t count() const;

  // Callers serialize writes to the cache. Writes invalidate borrowed data
  // references once publication begins.
  std::uint16_t create(const FloorData &data);
  void update(std::uint16_t id, const FloorData &data);

private:
  static constexpr auto Index = eld::cache::IndexId::Config;

  static constexpr std::uint16_t ArchiveId = 2;

  static constexpr std::string_view DataFile = "flo.dat";

  static constexpr std::string_view IndexFile = "flo.idx";

  struct Tables {
    explicit Tables(eld::archive::Archive source);

    eld::archive::Archive archive;
    eld::definition::DefinitionIndex index;
  };

  const Tables &tables() const;
  static FloorData decode(const Tables &source, std::uint16_t id);
  std::uint16_t write(std::optional<std::uint16_t> id, const FloorData &data);

  eld::cache::Store config_;
  mutable std::optional<Tables> tables_;
  mutable std::unordered_map<std::uint16_t, FloorData> dataCache_;
};

} // namespace eld::floor
