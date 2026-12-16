#include <cstdint>
#include <optional>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "definition/location/LocationDecoder.h"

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
