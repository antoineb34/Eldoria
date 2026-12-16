#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "archive/Archive.h"
#include "cache/Cache.h"
#include "font/BitmapFont.h"
#include "font/FontDecoder.h"

namespace eld::font {

class FontStore {
public:
  explicit FontStore(const eld::cache::Cache &cache);

  const BitmapFont &data(std::uint16_t id) const;
  std::optional<BitmapFont> find(std::uint16_t id) const;

  std::vector<std::uint16_t> listIds() const;

  bool contains(std::uint16_t id) const;

  std::size_t count() const;

private:
  BitmapFont loadData(std::uint16_t id) const;

  static constexpr auto Index = eld::cache::IndexId::Config;

  static constexpr std::uint16_t ArchiveId = 1;

  static constexpr std::string_view IndexFile = "index.dat";

  eld::archive::Archive archive_;
  FontDecoder decoder_;
  mutable std::unordered_map<std::uint16_t, BitmapFont> dataCache_;
};

} // namespace eld::font
