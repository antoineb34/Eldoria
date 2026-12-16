#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "archive/ArchiveFormat.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "binary/ByteWriter.h"
#include "cache/Cache.h"
#include "definition/DefinitionIndex.h"
#include "definition/floor/FloorDecoder.h"
#include "definition/floor/FloorEncoder.h"
#include "definition/floor/FloorStore.h"

namespace {

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;
using eld::archive::Archive;
using eld::archive::ArchiveCompression;
using eld::archive::ArchiveReader;
using eld::archive::ArchiveWriter;
using eld::archive::hashName;
using eld::binary::ByteWriter;
using eld::binary::CompressionType;
using eld::cache::Cache;
using eld::cache::IndexId;
using eld::definition::DefinitionIndex;
using eld::floor::FloorDefinition;
using eld::floor::FloorDecoder;
using eld::floor::FloorEncoder;
using eld::floor::FloorStore;

constexpr std::uint16_t ConfigId = 2;
constexpr std::array CacheFiles{
    "main_file_cache.dat", "main_file_cache.idx0", "main_file_cache.idx1",
    "main_file_cache.idx2", "main_file_cache.idx3", "main_file_cache.idx4"};

const std::vector<Bytes> OriginalRecords{
    {1, 0, 32, 64, 6, 'a', 10, 0},
    {5, 3, 1, 0, 0, 255, 0}, // An equivalent noncanonical opcode order.
    {3, 2, 42, 0}};

ArchiveWriter makeArchive(Bytes data, Bytes index) {
  return ArchiveWriter({
      {hashName("unrelated"), Bytes(160, 37)},
      {hashName("flo.idx"), std::move(index)},
      {hashName("flo.dat"), std::move(data)},
      {hashName("unrelated"), Bytes(80, 13)},
      {hashName("flo.dat"), {97, 13, 22}},
      {hashName("flo.idx"), {98, 14, 23}},
  });
}

ArchiveWriter makeArchive(const std::vector<Bytes> &records) {
  ByteWriter data;
  ByteWriter index;
  const auto count = static_cast<std::uint16_t>(records.size());
  data.writeU16(count);
  index.writeU16(count);
  for (const auto &record : records) {
    data.writeBytes(record);
    index.writeU16(static_cast<std::uint16_t>(record.size()));
  }
  return makeArchive(data.takeData(), index.takeData());
}

struct CacheFixture {
  fs::path root;

  CacheFixture() {
    auto pattern = (fs::temp_directory_path() / "eldoria-floors-XXXXXX").string();
    const auto *created = ::mkdtemp(pattern.data());
    REQUIRE(created);
    root = created;
    for (const auto *name : CacheFiles) {
      REQUIRE(std::ofstream(root / name, std::ios::binary));
    }
    auto config = cache().open(IndexId::Config);
    REQUIRE(config.create({{1}, CompressionType::None}) == 0);
    REQUIRE(config.create({{2}, CompressionType::None}) == 1);
    REQUIRE(config.create({{3}, CompressionType::None}) == ConfigId);
  }

  ~CacheFixture() {
    std::error_code ignored;
    fs::remove_all(root, ignored);
  }

  Cache cache() const { return Cache(root); }

  void write(const ArchiveWriter &archive,
             ArchiveCompression inner = ArchiveCompression::None,
             CompressionType outer = CompressionType::None) const {
    cache().open(IndexId::Config).update(ConfigId, {archive.serialize(inner), outer});
  }

  std::vector<Bytes> snapshot() const {
    std::vector<Bytes> result;
    for (const auto *name : CacheFiles) {
      std::ifstream input(root / name, std::ios::binary);
      REQUIRE(input);
      result.emplace_back(std::istreambuf_iterator<char>(input),
                          std::istreambuf_iterator<char>());
    }
    return result;
  }
};

std::span<const std::uint8_t> storedMember(const Archive &archive, std::uint16_t id) {
  const auto &member = archive.get(id);
  return std::span(archive.payload()).subspan(member.data.offset, member.data.size);
}

void checkMembersPreserved(const Archive &original, const Archive &saved) {
  REQUIRE(saved.count() == original.count());
  CHECK(saved.header().compressed() == original.header().compressed());
  const auto dataId = original.get("flo.dat").id;
  const auto indexId = original.get("flo.idx").id;
  for (const auto &member : original.list()) {
    CAPTURE(member.id);
    const auto &result = saved.list()[member.id];
    CHECK(result.id == member.id);
    CHECK(result.nameHash == member.nameHash);
    CHECK(result.compressed() == member.compressed());
    if (member.id != dataId && member.id != indexId) {
      CHECK(result.payload == member.payload);
      CHECK(std::ranges::equal(storedMember(saved, member.id),
                               storedMember(original, member.id)));
    }
  }
}

} // namespace

TEST_CASE("FloorEncoder writes every native field in canonical order", "[floor]") {
  const FloorDefinition floor{.rgb = 0, .textureId = 255, .secondaryRgb = 0xffffff,
                        .overlay = true, .occlude = false, .name = std::string("A\0B", 3)};
  const Bytes expected{3, 1, 0, 0, 0, 2, 255, 5, 6, 'A', 0, 'B', 10,
                       7, 255, 255, 255, 0};
  const FloorEncoder encoder;
  const FloorDecoder decoder;
  CHECK(encoder.encode(floor) == expected);
  CHECK(decoder.decode(expected) == floor);
  CHECK(encoder.encode(decoder.decode(expected)) == expected);
  CHECK(encoder.encode(floor) == expected);

  CHECK(encoder.encode({}) == Bytes{0});
  CHECK(decoder.decode(Bytes{0}) == FloorDefinition{});
  CHECK(encoder.encode(decoder.decode(Bytes{6, 10, 0})) == Bytes{0});
  CHECK(encoder.encode(decoder.decode(Bytes{5, 3, 0})) == Bytes{3, 5, 0});
  const FloorDefinition boundary{.rgb = 0xffffff, .textureId = 0, .secondaryRgb = 0};
  CHECK(decoder.decode(encoder.encode(boundary)) == boundary);
}

TEST_CASE("FloorEncoder validates field widths and the indexed record length", "[floor]") {
  FloorDefinition longest{.name = std::string(65532, 'a')};
  const FloorEncoder encoder;
  const auto record = encoder.encode(longest);
  REQUIRE(record.size() == 65535);
  CHECK(FloorDecoder{}.decode(record) == longest);
  longest.overlay = true;
  CHECK_THROWS_AS(encoder.encode(longest), std::invalid_argument);

  FloorDefinition invalid;
  SECTION("primary RGB") { invalid.rgb = 0x1000000; }
  SECTION("secondary RGB") { invalid.secondaryRgb = 0x1000000; }
  SECTION("texture ID") { invalid.textureId = 256; }
  SECTION("name delimiter") { invalid.name = "a\nb"; }
  SECTION("name length") { invalid.name.resize(65533, 'a'); }
  Bytes output{42};
  CHECK_THROWS_AS(output = encoder.encode(invalid), std::invalid_argument);
  CHECK(output == Bytes{42});
}

TEST_CASE("FloorDecoder rejects truncated, invalid and trailing fields", "[floor]") {
  const auto malformed = GENERATE(Bytes{}, Bytes{3}, Bytes{1, 0, 0},
                                  Bytes{2}, Bytes{7, 0}, Bytes{6, 'x'},
                                  Bytes{4, 0}, Bytes{0, 3});
  CHECK_THROWS(FloorDecoder{}.decode(malformed));
}

TEST_CASE("FloorStore validates the entire definition index at open", "[floor]") {
  const CacheFixture fixture;
  Bytes data{0, 2, 0, 0};
  Bytes index{0, 2, 0, 1, 0, 1};
  SECTION("mismatched counts") { index[1] = 1; }
  SECTION("truncated index") { index.pop_back(); }
  SECTION("extra index bytes") { index.push_back(0); }
  SECTION("empty later record") { index.back() = 0; }
  SECTION("truncated later record") { index.back() = 2; }
  SECTION("unindexed data") { data.push_back(0); }
  fixture.write(makeArchive(std::move(data), std::move(index)));
  CHECK_THROWS_AS(FloorStore(fixture.cache()), std::runtime_error);
}

TEST_CASE("FloorStore creates and replaces definitions with cold archive verification",
          "[floor]") {
  const auto inner = GENERATE(ArchiveCompression::None,
                              ArchiveCompression::WholeBzip2,
                              ArchiveCompression::MemberBzip2);
  const auto outer = GENERATE(CompressionType::None, CompressionType::Gzip,
                              CompressionType::Bzip2);
  const CacheFixture fixture;
  fixture.write(makeArchive(OriginalRecords), inner, outer);
  const auto cache = fixture.cache();
  const auto configs = cache.open(IndexId::Config);
  const ArchiveReader reader;
  const auto original = reader.read(configs, ConfigId);
  const auto originalFile = configs.get(ConfigId);
  const auto neighbor = configs.get(1).storedBytes();
  FloorStore floors(cache);
  REQUIRE(floors.listIds() == std::vector<std::uint16_t>{0, 1, 2});
  CHECK(*floors.read(0) == FloorDecoder{}.decode(OriginalRecords[0]));
  CHECK(*floors.read(2) == FloorDecoder{}.decode(OriginalRecords[2]));
  CHECK_FALSE(floors.find(3));
  CHECK_THROWS_AS(*floors.read(3), std::out_of_range);

  const FloorDefinition newFloor{.rgb = 0x010203, .overlay = true, .occlude = false,
                           .name = "New paving"};
  const auto newId = floors.create(newFloor);
  REQUIRE(newId == 3);
  CHECK(floors.count() == 4);
  CHECK(*floors.read(newId) == newFloor);
  const auto appended = reader.read(Cache(fixture.root).open(IndexId::Config), ConfigId);
  checkMembersPreserved(original, appended);
  const auto &appendedData = appended.get("flo.dat").payload;
  const DefinitionIndex appendedIndex(appendedData, appended.get("flo.idx").payload, "Floor");
  REQUIRE(appendedIndex.count() == 4);
  for (std::uint16_t id = 0; id < OriginalRecords.size(); ++id) {
    CHECK(std::ranges::equal(appendedIndex.record(id, appendedData), OriginalRecords[id]));
  }

  const FloorDefinition replacement{.textureId = 0, .secondaryRgb = 0x445566,
                              .name = "Replacement"};
  const auto cached = *floors.read(0);
  floors.update(0, replacement);
  CHECK(floors.count() == 4);
  CHECK(*floors.read(0) == replacement);
  CHECK(*floors.read(0) != cached);
  // A caller can also supply a reference borrowed from the store itself.
  floors.update(3, *floors.read(0));
  CHECK(*floors.read(3) == replacement);
  const auto coldCache = fixture.cache();
  CHECK(*FloorStore(coldCache).read(0) == replacement);
  const auto file = coldCache.open(IndexId::Config).get(ConfigId);
  CHECK(file.compression() == outer);
  CHECK(file.entry().firstSector != originalFile.entry().firstSector);
  CHECK(configs.get(1).storedBytes() == neighbor);
  const auto saved = reader.read(coldCache.open(IndexId::Config), ConfigId);
  checkMembersPreserved(original, saved);
  const auto &savedData = saved.get("flo.dat").payload;
  const DefinitionIndex savedIndex(savedData, saved.get("flo.idx").payload, "Floor");
  REQUIRE(savedIndex.count() == 4);
  CHECK(FloorDecoder{}.decode(savedIndex.record(0, savedData)) == replacement);
  CHECK(FloorDecoder{}.decode(savedIndex.record(newId, savedData)) == replacement);
  for (const auto id : {1, 2}) {
    CHECK(std::ranges::equal(savedIndex.record(id, savedData), OriginalRecords[id]));
  }
}

TEST_CASE("FloorStore composes successive serialized writes against the current archive", "[floor]") {
  const CacheFixture fixture;
  fixture.write(makeArchive(OriginalRecords));
  const auto cache = fixture.cache();
  FloorStore earlier(cache);
  FloorStore later(cache);
  const auto cached = earlier.read(0);
  const FloorDefinition replacement{.name = "Updated by another authoring operation"};
  later.update(0, replacement);
  CHECK(earlier.read(0) == cached);
  CHECK(earlier.create({.rgb = 53}) == 3);
  CHECK(*earlier.read(0) == replacement);
  CHECK(*FloorStore(cache).read(0) == replacement);
}

TEST_CASE("FloorStore failures leave the complete disposable cache unchanged", "[floor]") {
  const CacheFixture fixture;
  fixture.write(makeArchive(OriginalRecords), ArchiveCompression::WholeBzip2);
  const auto cache = fixture.cache();
  FloorStore floors(cache);
  const auto original = fixture.snapshot();
  CHECK_THROWS_AS(floors.create({.textureId = 256}), std::invalid_argument);
  CHECK_THROWS_AS(floors.update(0, {.rgb = 0x1000000}), std::invalid_argument);
  CHECK_THROWS_AS(floors.update(3, {}), std::out_of_range);
  CHECK(fixture.snapshot() == original);
  CHECK(*floors.read(0) == FloorDecoder{}.decode(OriginalRecords[0]));

  // An older Store must revalidate a later writer's source tables.
  fixture.write(makeArchive({0, 1, 0}, {0, 1, 0, 2}));
  const auto invalidArchive = fixture.snapshot();
  CHECK_THROWS_AS(floors.create({}), std::runtime_error);
  CHECK(fixture.snapshot() == invalidArchive);
}

TEST_CASE("FloorStore distinguishes native archive headers from cache wrappers", "[floor]") {
  const CacheFixture fixture;
  auto writer = makeArchive(OriginalRecords);
  const auto decodedSize = writer.serialize().size() - eld::archive::format::HeaderSize;
  const auto fillerSize = 0x1f8b00 - decodedSize - eld::archive::format::TableEntrySize;
  writer.add({hashName("gzip_like_archive_size"), Bytes(fillerSize, 19)});
  fixture.write(writer, ArchiveCompression::WholeBzip2);

  const auto cache = fixture.cache();
  const auto config = cache.open(IndexId::Config);
  REQUIRE(config.get(ConfigId).compression() == CompressionType::Gzip);
  FloorStore floors(cache);
  const auto id = floors.create({.name = "Native body"});
  const auto published = ArchiveReader{}.read(config.get(ConfigId).storedBytes());
  CHECK(published.header().compressed());
  CHECK(floors.read(id)->name == "Native body");
}

TEST_CASE("FloorStore allocates the final native ID and rejects a full table", "[floor]") {
  const CacheFixture fixture;
  fixture.write(makeArchive(std::vector<Bytes>(65534, Bytes{0})));
  FloorStore floors(fixture.cache());
  CHECK(*floors.read(0) == FloorDefinition{});
  CHECK(*floors.read(65533) == FloorDefinition{});
  const FloorDefinition last{.rgb = 0xffffff, .name = "Final floor"};
  CHECK(floors.create(last) == 65534);
  CHECK(floors.count() == 65535);
  CHECK(*floors.read(65534) == last);
  const auto full = fixture.snapshot();
  CHECK_THROWS_AS(floors.create({}), std::out_of_range);
  CHECK_THROWS_AS(floors.update(65535, {}), std::out_of_range);
  CHECK(fixture.snapshot() == full);
}

TEST_CASE("Every floor in the native cache fixture round trips deterministically",
          "[floor][cache-fixture]") {
  const auto *path = std::getenv("ELDORIA_ASSET_TEST_CACHE");
  if (!path || !*path) {
    SKIP("Set ELDORIA_ASSET_TEST_CACHE to the native review cache");
  }
  INFO(path);
  const Cache cache(path);
  const auto archive = ArchiveReader{}.read(cache.open(IndexId::Config), ConfigId);
  const auto &data = archive.get("flo.dat").payload;
  const DefinitionIndex index(data, archive.get("flo.idx").payload, "Floor");
  const FloorStore floors(cache);
  const FloorDecoder decoder;
  const FloorEncoder encoder;
  REQUIRE(floors.count() == index.count());
  REQUIRE(index.count() > 0);
  std::size_t identical = 0;
  std::size_t overlays = 0;
  for (const auto id : floors.listIds()) {
    CAPTURE(id);
    const auto input = index.record(id, data);
    const auto original = decoder.decode(input);
    const auto output = encoder.encode(original);
    const auto saved = decoder.decode(output);
    CHECK(*floors.read(id) == original);
    CHECK(saved == original);
    CHECK(encoder.encode(original) == output);
    CHECK(encoder.encode(saved) == output);
    identical += std::ranges::equal(input, output);
    overlays += original.overlay;
  }
  REQUIRE(overlays > 0);
  std::cout << "Floor fixture " << path << " records=" << index.count()
            << " identical=" << identical << " overlays=" << overlays << '\n';
}
