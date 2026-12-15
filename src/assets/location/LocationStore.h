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
#include "location/LocationData.h"
#include "location/LocationDecoder.h"

namespace eld::location
{

  class LocationStore
  {
  public:
    explicit LocationStore(const eld::cache::Cache &cache);
    explicit LocationStore(std::shared_ptr<const eld::archive::Archive> archive);

    std::shared_ptr<const LocationData> data(std::uint16_t id) const;

    std::shared_ptr<const LocationData> find(std::uint16_t id) const;

    std::vector<std::uint16_t> listIds() const;

    bool contains(std::uint16_t id) const;

    std::size_t count() const;

  private:
    LocationData loadData(std::uint16_t id) const;

    // Both helpers are called with cacheMutex_ held.
    std::shared_ptr<const LocationData> cachedDefinition(std::uint16_t id) const;

    const eld::definition::DefinitionIndex &definitionIndex() const;

    static constexpr auto Index = eld::cache::IndexId::Config;

    static constexpr std::uint16_t ArchiveId = 2;

    static constexpr std::string_view DataFile = "loc.dat";

    static constexpr std::string_view IndexFile = "loc.idx";

    std::shared_ptr<const eld::archive::Archive> archive_;
    LocationDecoder decoder_;

    mutable std::mutex cacheMutex_;
    mutable std::optional<eld::definition::DefinitionIndex> definitionIndex_;
    mutable std::unordered_map<std::uint16_t, std::shared_ptr<const LocationData>> dataCache_;
  };

} // namespace eld::location
