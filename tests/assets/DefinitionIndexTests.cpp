#include <cstdint>
#include <stdexcept>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "content/definition/DefinitionIndex.h"

using eld::definition::DefinitionIndex;

TEST_CASE("Definition index returns record views in any order",
          "[definition]") {
  const std::vector<std::uint8_t> data{0, 3, 0, 14, 3, 0, 17, 18, 0};
  const std::vector<std::uint8_t> index{0, 3, 0, 1, 0, 3, 0, 3};
  const DefinitionIndex definitions(data, index, "Location");

  REQUIRE(definitions.count() == 3);
  const auto last = definitions.record(2, data);
  CHECK(last.data() == data.data() + 6);
  CHECK(last.size() == 3);
  const auto first = definitions.record(0, data);
  CHECK(first.data() == data.data() + 2);
  CHECK(first.size() == 1);
  const auto middle = definitions.record(1, data);
  CHECK(middle.data() == data.data() + 3);
  CHECK(middle.size() == 3);
  CHECK_THROWS_AS(definitions.record(3, data), std::out_of_range);
}

TEST_CASE("Definition index accepts an empty table", "[definition]") {
  const std::vector<std::uint8_t> empty{0, 0};
  const DefinitionIndex definitions(empty, empty, "Item");
  CHECK(definitions.count() == 0);
  CHECK_THROWS_AS(definitions.record(0, empty), std::out_of_range);
}

TEST_CASE("Definition index rejects malformed tables", "[definition]") {
  std::vector<std::uint8_t> data{0, 1, 0};
  std::vector<std::uint8_t> index{0, 1, 0, 1};

  SECTION("missing data count") { data.resize(1); }
  SECTION("missing index count") { index.resize(1); }
  SECTION("mismatched counts") { index[1] = 0; }
  SECTION("missing length byte") { index.pop_back(); }
  SECTION("trailing index bytes") { index.push_back(0); }
  SECTION("record extends beyond data") { index[3] = 2; }
  SECTION("zero-length record") { index[3] = 0; }
  SECTION("unindexed data bytes") { data.push_back(0); }

  CHECK_THROWS_AS(DefinitionIndex(data, index, "NPC"), std::runtime_error);
}
