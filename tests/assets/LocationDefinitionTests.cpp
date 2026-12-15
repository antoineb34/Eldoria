#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "archive/ArchiveHashes.h"
#include "archive/ArchiveParser.h"
#include "archive/ArchiveWriter.h"
#include "item/ItemLoader.h"
#include "location/LocationDecoder.h"
#include "location/LocationLoader.h"
#include "npc/NpcLoader.h"

TEST_CASE("Location morph tables keep fallback and indexed IDs separate",
          "[location]") {
  const std::vector<std::uint8_t> record{
      92, 0, 3, 255, 255, 0, 9, 1, 255, 255, 0, 7, 0};
  const auto location = eld::location::LocationDecoder{}.decode(record);

  CHECK(location.morphVarbitId == 3);
  CHECK_FALSE(location.morphVarpId.has_value());
  CHECK(location.morphIds ==
        std::vector<std::optional<std::uint16_t>>{std::nullopt, 7});
  CHECK(location.morphFallbackId == 9);
}

TEST_CASE("Location morph tables reset when replaced by opcode 77",
          "[location]") {
  const std::vector<std::uint8_t> record{
      92, 0, 3, 255, 255, 0, 9, 1, 255, 255, 0, 7,
      77, 255, 255, 0, 4, 0, 0, 8, 0};
  const auto location = eld::location::LocationDecoder{}.decode(record);

  CHECK_FALSE(location.morphVarbitId.has_value());
  CHECK(location.morphVarpId == 4);
  CHECK(location.morphIds == std::vector<std::optional<std::uint16_t>>{8});
  CHECK_FALSE(location.morphFallbackId.has_value());
}

TEST_CASE("A native null fallback adds no indexed morph entry", "[location]") {
  const std::vector<std::uint8_t> record{
      92, 255, 255, 255, 255, 255, 255, 0, 255, 255, 0};
  const auto location = eld::location::LocationDecoder{}.decode(record);

  CHECK(location.morphIds ==
        std::vector<std::optional<std::uint16_t>>{std::nullopt});
  CHECK_FALSE(location.morphFallbackId.has_value());
}

TEST_CASE("Definition loaders keep their shared configuration archive alive",
          "[location][definition]") {
  using eld::archive::hashName;
  using Bytes = std::vector<std::uint8_t>;
  const Bytes data{0, 1, 0};
  const Bytes index{0, 1, 0, 1};
  const eld::archive::ArchiveWriter writer({
      {hashName("loc.dat"), data}, {hashName("loc.idx"), index},
      {hashName("obj.dat"), data}, {hashName("obj.idx"), index},
      {hashName("npc.dat"), data}, {hashName("npc.idx"), index}
  });

  std::weak_ptr<const eld::archive::Archive> lifetime;
  {
    auto archive = std::make_shared<const eld::archive::Archive>(
        eld::archive::ArchiveParser{}.parseOrThrow(writer.serialize()));
    lifetime = archive;
    const eld::location::LocationLoader locations(archive);
    const eld::item::ItemLoader items(archive);
    const eld::npc::NpcLoader npcs(archive);
    archive.reset();

    CHECK(lifetime.use_count() == 3);
    REQUIRE(locations.count() == 1);
    REQUIRE(items.count() == 1);
    REQUIRE(npcs.count() == 1);
    CHECK(locations.data(0).id == 0);
    CHECK(items.data(0).id == 0);
    CHECK(npcs.data(0).id == 0);
  }
  CHECK(lifetime.expired());
}
