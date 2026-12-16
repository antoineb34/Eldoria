#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "binary/ByteWriter.h"
#include "definition/DefinitionIndex.h"
#include "definition/DefinitionWriter.h"
#include "definition/location/LocationDecoder.h"
#include "definition/location/LocationEncoder.h"

using eld::definition::DefinitionIndex;
using eld::definition::DefinitionWriter;

TEST_CASE(
    "Appending a definition updates both counts and retains existing bytes",
    "[definition]") {
  const std::vector<std::uint8_t> data{0, 2, 98, 255, 0, 19, 0, 0};
  const std::vector<std::uint8_t> index{0, 2, 0, 3, 0, 3};
  eld::location::LocationDefinition location;
  location.name = "Gate";
  const auto record = eld::location::LocationEncoder{}.encode(location);

  const auto appended = DefinitionWriter{}.append(data, index, record);
  CHECK(appended.id == 2);
  CHECK(appended.index == std::vector<std::uint8_t>{0, 3, 0, 3, 0, 3, 0, 7});
  CHECK(appended.data == std::vector<std::uint8_t>{0, 3, 98, 255, 0, 19, 0, 0,
                                                   2, 'G', 'a', 't', 'e', 10,
                                                   0});

  const DefinitionIndex definitions(appended.data, appended.index, "Location");
  CHECK(definitions.count() == 3);
  CHECK(eld::location::LocationDecoder{}
            .decode(definitions.record(appended.id, appended.data))
            .name == "Gate");
}

TEST_CASE("Replacing a definition preserves IDs and both neighboring records",
          "[definition]") {
  const std::vector<std::uint8_t> data{0, 3, 98, 255, 0, 14, 3, 0, 19, 0, 0};
  const std::vector<std::uint8_t> index{0, 3, 0, 3, 0, 3, 0, 3};

  SECTION("record grows") {
    const std::vector<std::uint8_t> record{14, 2, 15, 3, 0};
    const auto replaced = DefinitionWriter{}.replace(data, index, 1, record);

    CHECK(replaced.id == 1);
    CHECK(replaced.index == std::vector<std::uint8_t>{0, 3, 0, 3, 0, 5, 0, 3});
    CHECK(replaced.data == std::vector<std::uint8_t>{0, 3, 98, 255, 0, 14, 2,
                                                     15, 3, 0, 19, 0, 0});
    const DefinitionIndex definitions(replaced.data, replaced.index,
                                      "Location");
    const auto decoded = eld::location::LocationDecoder{}.decode(
        definitions.record(replaced.id, replaced.data));
    CHECK(decoded.width == 2);
    CHECK(decoded.length == 3);
  }

  SECTION("record shrinks") {
    const std::vector<std::uint8_t> record{0};
    const auto replaced = DefinitionWriter{}.replace(data, index, 1, record);

    CHECK(replaced.id == 1);
    CHECK(replaced.index == std::vector<std::uint8_t>{0, 3, 0, 3, 0, 1, 0, 3});
    CHECK(replaced.data ==
          std::vector<std::uint8_t>{0, 3, 98, 255, 0, 0, 19, 0, 0});
  }
}

TEST_CASE("Definition writing enforces native length, ID and count limits",
          "[definition]") {
  constexpr auto Max = std::numeric_limits<std::uint16_t>::max();
  const std::vector<std::uint8_t> empty{0, 0};
  const std::vector<std::uint8_t> record{0};
  const DefinitionWriter writer;

  SECTION("maximum length at the first ID") {
    const std::vector<std::uint8_t> largest(Max, 0);
    const auto result = writer.append(empty, empty, largest);
    CHECK(result.id == 0);
    CHECK(result.index == std::vector<std::uint8_t>{0, 1, 255, 255});
    const DefinitionIndex definitions(result.data, result.index, "Definition");
    CHECK(definitions.record(0, result.data).size() == Max);
  }

  SECTION("invalid lengths or ID") {
    const std::vector<std::uint8_t> tooLarge(static_cast<std::size_t>(Max) + 1);
    const std::vector<std::uint8_t> data{0, 1, 0};
    const std::vector<std::uint8_t> index{0, 1, 0, 1};
    CHECK_THROWS_AS(writer.append(empty, empty, {}), std::invalid_argument);
    CHECK_THROWS_AS(writer.append(empty, empty, tooLarge),
                    std::invalid_argument);
    CHECK_THROWS_AS(writer.replace(data, index, 0, {}), std::invalid_argument);
    CHECK_THROWS_AS(writer.replace(data, index, 0, tooLarge),
                    std::invalid_argument);
    CHECK_THROWS_AS(writer.replace(data, index, 1, record), std::out_of_range);
  }

  SECTION("already full") {
    eld::binary::ByteWriter data;
    eld::binary::ByteWriter index;
    data.writeU16(Max - 1);
    index.writeU16(Max - 1);
    for (std::uint16_t id = 0; id < Max - 1; ++id) {
      data.writeU8(0);
      index.writeU16(1);
    }
    const auto full = writer.append(data.data(), index.data(), record);
    CHECK(full.id == Max - 1);
    CHECK_THROWS_AS(writer.append(full.data, full.index, record),
                    std::out_of_range);
    CHECK(writer.replace(full.data, full.index, Max - 1, record).data ==
          full.data);
  }

  SECTION("malformed source pair") {
    const std::vector<std::uint8_t> index{0, 1, 0, 1};
    CHECK_THROWS_AS(writer.append(empty, index, record), std::runtime_error);
    CHECK_THROWS_AS(writer.replace(empty, index, 0, record),
                    std::runtime_error);
  }
}
