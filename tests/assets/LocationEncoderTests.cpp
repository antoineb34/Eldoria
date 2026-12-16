#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "definition/location/LocationDecoder.h"
#include "definition/location/LocationEncoder.h"

using eld::location::LocationDefinition;
using eld::location::LocationDecoder;
using eld::location::LocationEncoder;

TEST_CASE("Location encoder omits native defaults and the table ID",
          "[location]") {
  LocationDefinition source;

  const auto record = LocationEncoder{}.encode(source);
  REQUIRE(record == std::vector<std::uint8_t>{0});

  const auto result = LocationDecoder{}.decode(record);
  CHECK(result.name == "null");
  CHECK(result.width == 1);
  CHECK(result.length == 1);
  CHECK(result.solid);
  CHECK(result.impenetrable);
  CHECK(result.castsShadow);
  CHECK(result.decorDisplacement == 16);
  CHECK(result.scaleX == 128);
  CHECK(result.scaleY == 128);
  CHECK(result.scaleZ == 128);
  CHECK(result.morphIds.empty());
}

TEST_CASE("Location encoding round trips all native fields", "[location]") {
  const LocationDefinition source{
      .name = "Gate",
      .description = std::string("A\0gate", 6),
      .models = {{0, 0}, {65535, 22}},
      .recolors = {{65535, 1}, {2, 65535}},
      .width = 255,
      .length = 2,
      .solid = false,
      .impenetrable = false,
      .contouredGround = true,
      .nonFlatShading = true,
      .modelClipped = true,
      .rotated = true,
      .castsShadow = false,
      .obstructsGround = true,
      .hollow = true,
      .interactionType = 0,
      .animationId = 65534,
      .decorDisplacement = 255,
      .ambient = -128,
      .contrast = 127,
      .actions = {"Open", "", "Read", "", "Close"},
      .mapFunctionId = 0,
      .mapSceneId = 32768,
      .scaleX = 0,
      .scaleY = 65535,
      .scaleZ = 129,
      .offsetX = -32768,
      .offsetY = 32767,
      .offsetZ = -1,
      .surroundings = 255,
      .supportItems = 0,
      .morphVarbitId = 0,
      .morphVarpId = 65534,
      .morphIds = {0, std::nullopt, 65534},
      .morphFallbackId = 0,
  };

  const auto result =
      LocationDecoder{}.decode(LocationEncoder{}.encode(source));
  CHECK(result.name == source.name);
  CHECK(result.description == source.description);
  REQUIRE(result.models.size() == source.models.size());
  for (std::size_t index = 0; index < result.models.size(); ++index) {
    CHECK(result.models[index].id == source.models[index].id);
    CHECK(result.models[index].type == source.models[index].type);
  }
  REQUIRE(result.recolors.size() == source.recolors.size());
  for (std::size_t index = 0; index < result.recolors.size(); ++index) {
    CHECK(result.recolors[index].source == source.recolors[index].source);
    CHECK(result.recolors[index].destination ==
          source.recolors[index].destination);
  }
  CHECK(result.width == source.width);
  CHECK(result.length == source.length);
  CHECK(result.solid == source.solid);
  CHECK(result.impenetrable == source.impenetrable);
  CHECK(result.contouredGround == source.contouredGround);
  CHECK(result.nonFlatShading == source.nonFlatShading);
  CHECK(result.modelClipped == source.modelClipped);
  CHECK(result.rotated == source.rotated);
  CHECK(result.castsShadow == source.castsShadow);
  CHECK(result.obstructsGround == source.obstructsGround);
  CHECK(result.hollow == source.hollow);
  CHECK(result.interactionType == source.interactionType);
  CHECK(result.animationId == source.animationId);
  CHECK(result.decorDisplacement == source.decorDisplacement);
  CHECK(result.ambient == source.ambient);
  CHECK(result.contrast == source.contrast);
  CHECK(result.actions == source.actions);
  CHECK(result.mapFunctionId == source.mapFunctionId);
  CHECK(result.mapSceneId == source.mapSceneId);
  CHECK(result.scaleX == source.scaleX);
  CHECK(result.scaleY == source.scaleY);
  CHECK(result.scaleZ == source.scaleZ);
  CHECK(result.offsetX == source.offsetX);
  CHECK(result.offsetY == source.offsetY);
  CHECK(result.offsetZ == source.offsetZ);
  CHECK(result.surroundings == source.surroundings);
  CHECK(result.supportItems == source.supportItems);
  CHECK(result.morphVarbitId == source.morphVarbitId);
  CHECK(result.morphVarpId == source.morphVarpId);
  CHECK(result.morphIds == source.morphIds);
  CHECK(result.morphFallbackId == source.morphFallbackId);
}

TEST_CASE(
    "Location encoding uses untyped models and the no-fallback morph opcode",
    "[location]") {
  LocationDefinition source;
  source.models = {{258, std::nullopt}};
  source.morphIds = {std::nullopt};

  const auto record = LocationEncoder{}.encode(source);
  REQUIRE(record == std::vector<std::uint8_t>{5, 1, 1, 2, 77, 255, 255, 255,
                                              255, 0, 255, 255, 0});
  const auto result = LocationDecoder{}.decode(record);
  REQUIRE(result.models.size() == 1);
  CHECK(result.models.front().id == 258);
  CHECK_FALSE(result.models.front().type.has_value());
  CHECK(result.morphIds == source.morphIds);
  CHECK_FALSE(result.morphFallbackId.has_value());
}

TEST_CASE("Location encoding preserves the full native list widths",
          "[location]") {
  LocationDefinition source;
  source.models.resize(255, {1, 10});
  source.recolors.resize(255, {2, 3});
  source.morphIds.resize(256);
  source.morphIds.back() = 5;

  const auto result =
      LocationDecoder{}.decode(LocationEncoder{}.encode(source));
  CHECK(result.models.size() == 255);
  CHECK(result.recolors.size() == 255);
  CHECK(result.morphIds == source.morphIds);
}

TEST_CASE("Location encoder rejects definitions that cannot round trip",
          "[location]") {
  LocationDefinition location;

  SECTION("model count") { location.models.resize(256); }
  SECTION("mixed model formats") {
    location.models = {{1, 0}, {2, std::nullopt}};
  }
  SECTION("recolor count") { location.recolors.resize(256); }
  SECTION("morph count") { location.morphIds.resize(257); }
  SECTION("missing morph table") { location.morphVarpId = 0; }
  SECTION("reserved optional IDs") { location.animationId = 65535; }
  SECTION("reserved ID in a morph table") { location.morphIds = {65535}; }
  SECTION("native line terminator in a name") { location.name = "Gate\nPost"; }
  SECTION("native line terminator in an action") {
    location.actions[2] = "Open\n";
  }
  SECTION("reserved action") { location.actions[4] = "hidden"; }
  SECTION("record length") { location.description.resize(65533, 'x'); }

  CHECK_THROWS_AS(LocationEncoder{}.encode(location), std::invalid_argument);
}
