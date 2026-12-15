#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

#include "PacketDecoder.h"
#include "PlayerController.h"
#include "WorldPackets.h"
#include "WalkPackets.h"
#include "map/LocationSpawnDecoder.h"
#include "map/TerrainDecoder.h"
#include "map/TerrainPicker.h"
#include "render/scene/Transform.h"

namespace {

using eld::client::FacingDirection;
using eld::world::Region;
using eld::world::RegionCoord;
using eld::world::Terrain;
using eld::world::TerrainOrigin;
using eld::world::Tile;
using eld::world::TilePosition;
using eld::world::World;

struct Direction {
    const char* name;
    int dx;
    int dy;
    FacingDirection facing;
};

constexpr std::array Directions{
    Direction{"north", 0, 1, FacingDirection::North},
    Direction{"north-east", 1, 1, FacingDirection::NorthEast},
    Direction{"east", 1, 0, FacingDirection::East},
    Direction{"south-east", 1, -1, FacingDirection::SouthEast},
    Direction{"south", 0, -1, FacingDirection::South},
    Direction{"south-west", -1, -1, FacingDirection::SouthWest},
    Direction{"west", -1, 0, FacingDirection::West},
    Direction{"north-west", -1, 1, FacingDirection::NorthWest},
};

void addFlatRegion(World& world, const RegionCoord& region, std::size_t planes = 1) {
    constexpr auto size = World::RegionSize;
    const TerrainOrigin origin{region.x * size, region.y * size};
    std::vector<Tile> tiles(planes * size * size);
    for (std::size_t plane = 0; plane < planes; ++plane) {
        Tile tile;
        tile.sourcePlane = tile.scenePlane = static_cast<std::uint8_t>(plane);
        std::fill_n(tiles.begin() + plane * size * size, size * size, tile);
    }
    world.insertRegion(Region{
        World::regionId(region).value(),
        Terrain{origin, size, size, planes, std::vector<float>(planes * (size + 1) * (size + 1)),
                std::move(tiles)},
        {},
    });
}

TilePosition offset(TilePosition tile, const Direction& direction) {
    return {tile.x + direction.dx, tile.y + direction.dy, tile.plane};
}

void addTerrainTile(eld::render::ModelResource& model, int x, int y, float height) {
    if (model.meshes.empty()) {
        model.meshes.emplace_back();
    }
    auto& mesh = model.meshes.front();
    const float west = static_cast<float>(x);
    const float south = -static_cast<float>(y);
    const auto first = static_cast<std::uint32_t>(mesh.vertices.size());
    mesh.vertices.insert(mesh.vertices.end(), {
        {.position = {west, height, south}},
        {.position = {west + 1.0f, height, south}},
        {.position = {west + 1.0f, height, south - 1.0f}},
        {.position = {west, height, south - 1.0f}},
    });
    mesh.indices.insert(mesh.indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
}

eld::render::Camera topDownCamera(float x, float height, float z) {
    eld::render::Camera camera;
    camera.position = {x, height, z};
    camera.rotation.x = -std::numbers::pi_v<float> / 2.0f;
    camera.verticalFov = std::numbers::pi_v<float> / 2.0f;
    return camera;
}

} // namespace

TEST_CASE("Eight compass steps agree across pathfinding, movement and facing") {
    World world;
    addFlatRegion(world, {50, 50});
    const TilePosition center{3232, 3232, 0};
    const eld::world::Pathfinder pathfinder;

    for (const auto& direction : Directions) {
        CAPTURE(direction.name);
        REQUIRE(world.canMove(center, offset(center, direction)));
        eld::client::Player player{.tile = center};
        eld::client::PlayerController controller(player, world, pathfinder);
        const TilePosition target = offset(center, direction);
        const auto walk = controller.walkTo(target);

        CHECK(walk.source == center);
        REQUIRE(walk.path.status == eld::world::PathStatus::Success);
        REQUIRE(walk.path.tiles.size() == 1);
        CHECK(walk.path.tiles.front() == target);
        CHECK(player.facing == direction.facing);
        const auto midway = controller.update(0.075f);
        REQUIRE(midway.positionChanged);
        CHECK(player.tile == center);
        CHECK(player.local.x == Catch::Approx(0.5f + direction.dx * 0.25f));
        CHECK(player.local.y == Catch::Approx(0.5f + direction.dy * 0.25f));
        REQUIRE(controller.update(0.3f).stepCompleted);
        CHECK(player.tile == target);
        CHECK(player.local.x == 0.5f);
        CHECK(player.local.y == 0.5f);
    }
}

TEST_CASE("Native wall turns block the matching world edges") {
    constexpr std::array wallDirections{
        std::array{6, 0, 2, 4}, // Straight walls face west, north, east, south.
        std::array{7, 1, 3, 5}, // Diagonal walls face NW, NE, SE, SW.
    };
    const TilePosition center{3232, 3232, 0};

    for (std::size_t shape = 0; shape < wallDirections.size(); ++shape) {
        for (std::size_t rotation = 0; rotation < wallDirections[shape].size(); ++rotation) {
            CAPTURE(shape, rotation);
            World world;
            addFlatRegion(world, {50, 50});
            auto& region = *world.regionAt(center);
            const eld::world::Location wall{
                .tile = center,
                .shape = static_cast<std::uint8_t>(shape),
                .rotation = static_cast<eld::world::QuarterTurn>(rotation),
                .solid = true,
            };
            region.collision = eld::world::CollisionBuilder::build(region.terrain, {wall});
            const auto& blocked = Directions.at(wallDirections[shape][rotation]);

            CHECK_FALSE(world.canMove(center, offset(center, blocked)));
            CHECK_FALSE(world.canMove(offset(center, blocked), center));
            for (const auto& direction : Directions) {
                CAPTURE(direction.name);
                CHECK(region.collision.blocksOwnEdge(center, direction.dx, direction.dy)
                      == (direction.dx == blocked.dx && direction.dy == blocked.dy));
            }
        }
    }
}

TEST_CASE("Region seams preserve direction and consult both collision maps") {
    World world;
    for (const auto region : {RegionCoord{50, 50}, RegionCoord{51, 50},
                              RegionCoord{50, 51}, RegionCoord{51, 51}}) {
        addFlatRegion(world, region);
    }
    const TilePosition source{3263, 3263, 0};
    const eld::world::Pathfinder pathfinder;

    for (const int direction : {0, 1, 2}) {
        CAPTURE(Directions[direction].name);
        const auto target = offset(source, Directions[direction]);
        REQUIRE(World::regionCoordAt(target) != World::regionCoordAt(source));
        const auto route = pathfinder.findPath(world, source, target);
        REQUIRE(route.status == eld::world::PathStatus::Success);
        REQUIRE(route.tiles.size() == 1);
        CHECK(route.tiles.front() == target);
        CHECK(world.canMove(target, source));
    }

    const TilePosition east = offset(source, Directions[2]);
    world.regionAt(east)->collision.blockEdge(east, -1, 0);
    CHECK_FALSE(world.canMove(source, east));
    CHECK_FALSE(world.canMove(east, source));
    CHECK_FALSE(world.canMove(source, offset(source, Directions[1])));
}

TEST_CASE("Offline walk destination follows the remaining route across a region seam") {
    World world;
    addFlatRegion(world, {50, 50});
    addFlatRegion(world, {51, 50});
    const TilePosition source{3263, 3232, 0};
    const TilePosition seam{3264, 3232, 0};
    const TilePosition goal{3265, 3232, 0};
    const eld::world::Pathfinder pathfinder;
    eld::client::Player player{.tile = source};
    eld::client::PlayerController controller(player, world, pathfinder);

    CHECK_FALSE(controller.walkDestination());
    REQUIRE(controller.walkTo(goal).path.status == eld::world::PathStatus::Success);
    CHECK(controller.walkDestination() == goal);
    REQUIRE(controller.update(0.30f).stepCompleted);
    CHECK(player.tile == seam);
    CHECK(controller.walkDestination() == goal);

    SECTION("Completing the final step clears the destination") {
        REQUIRE(controller.continuePath());
        CHECK(controller.walkDestination() == goal);
        REQUIRE(controller.update(0.30f).stepCompleted);
        CHECK(player.tile == goal);
    }
    SECTION("A blocked next step clears the remaining route") {
        world.regionAt(seam)->collision.blockEdge(seam, 1, 0);
        CHECK_FALSE(controller.continuePath());
    }
    SECTION("An authoritative correction clears the remaining route") {
        REQUIRE(controller.correctTo(source));
        CHECK(player.tile == source);
    }
    CHECK_FALSE(controller.walkDestination());
}

TEST_CASE("Player movement preserves the validated upper plane across a region seam") {
    World world;
    addFlatRegion(world, {50, 50}, 2);
    addFlatRegion(world, {51, 50}, 2);
    const TilePosition source{3263, 3232, 1};
    const TilePosition seam{3264, 3232, 1};
    const TilePosition goal{3265, 3232, 1};
    world.regionAt(seam)->collision.blockTile({seam.x, seam.y, 0});
    REQUIRE(world.canMove(source, seam));

    const eld::world::Pathfinder pathfinder;
    eld::client::Player player{.tile = source};
    eld::client::PlayerController controller(player, world, pathfinder);
    REQUIRE(controller.correctTo(source));
    REQUIRE(controller.walkTo(goal).path.status == eld::world::PathStatus::Success);
    CHECK(controller.destinationTile() == seam);
    REQUIRE(controller.update(0.075f).positionChanged);
    CHECK(player.tile == source);
    REQUIRE(controller.update(0.15f).positionChanged);
    CHECK(player.tile == seam);
    REQUIRE(controller.update(0.3f).stepCompleted);
    REQUIRE(player.tile == seam);
    REQUIRE(controller.continuePath());
    REQUIRE(controller.update(0.3f).stepCompleted);
    CHECK(player.tile == goal);
}

TEST_CASE("Cache decoding and region lookup keep local X and Y distinct") {
    const RegionCoord region{50, 51};
    const auto id = World::regionId(region);
    REQUIRE(id == 12851);
    CHECK(World::regionCoordFromId(*id) == region);
    CHECK(World::regionCoordAt({3207, 3277, 2}) == region);
    CHECK_FALSE(World::regionId(World::regionCoordAt({-1, 3277, 0})));

    World world;
    addFlatRegion(world, region);
    const auto& terrain = world.region(*id)->terrain;
    const eld::world::TerrainLayerPosition absolute{3207, 3277, 0};
    CHECK(terrain.layerPosition(0, 7, 13) == absolute);
    CHECK(terrain.contains(absolute));

    std::vector<std::uint8_t> terrainBytes(eld::map::RegionTileCount * 2);
    for (std::size_t byte = 0; byte < terrainBytes.size(); byte += 2) {
        terrainBytes[byte] = 1;
    }
    constexpr auto first = 2 * (7 * 64 + 13);
    constexpr auto upper = first + 2 * 64 * 64;
    terrainBytes[first + 1] = 3;
    terrainBytes[upper + 1] = 4;
    const auto decoded = eld::map::TerrainDecoder{}.decode(terrainBytes, *id);
    CHECK(decoded.tile(0, 7, 13).height == -24);
    CHECK(decoded.tile(1, 7, 13).height == -56);
    CHECK(decoded.tile(0, 13, 7).height == 0);

    // ID delta 2 yields object 1. A two-byte smart stores placement + 1.
    constexpr unsigned placementSmart = 32768 + (2 << 12) + (7 << 6) + 13 + 1;
    const std::array<std::uint8_t, 6> locations{
        2, static_cast<std::uint8_t>(placementSmart >> 8),
        static_cast<std::uint8_t>(placementSmart), (10 << 2) | 3, 0, 0,
    };
    const auto objects = eld::map::LocationSpawnDecoder{}.decode(locations);
    REQUIRE(objects.size() == 1);
    CHECK(objects.front().x == 7);
    CHECK(objects.front().y == 13);
    CHECK(objects.front().plane == 2);
    CHECK(objects.front().rotation == 3);
}

TEST_CASE("Wire tiles and signed movement steps keep their axis order") {
    eld::protocol::WalkRequest request{.sequence = 1, .source = {3207, 3277, 2}};
    for (const auto& direction : Directions) {
        request.steps.push_back({static_cast<std::int8_t>(direction.dx),
                                 static_cast<std::int8_t>(direction.dy)});
    }

    eld::protocol::PacketDecoder decoder;
    decoder.append(eld::protocol::encode(request));
    const auto frame = decoder.next();
    REQUIRE(frame.has_value());
    REQUIRE(frame->payload.size() == 11 + 2 * Directions.size());
    CHECK(frame->payload[4] == 0x0c);
    CHECK(frame->payload[5] == 0x87);
    CHECK(frame->payload[6] == 0x0c);
    CHECK(frame->payload[7] == 0xcd);

    const auto walk = eld::protocol::decodeWalkRequest(*frame);
    CHECK(walk.sequence == request.sequence);
    CHECK(walk.source == request.source);
    REQUIRE(walk.steps.size() == Directions.size());
    for (std::size_t index = 0; index < Directions.size(); ++index) {
        CAPTURE(Directions[index].name);
        CHECK(frame->payload[11 + 2 * index] == static_cast<std::uint8_t>(Directions[index].dx));
        CHECK(frame->payload[12 + 2 * index] == static_cast<std::uint8_t>(Directions[index].dy));
        CHECK(walk.steps[index].dx == Directions[index].dx);
        CHECK(walk.steps[index].dy == Directions[index].dy);
    }

    REQUIRE_FALSE(decoder.next().has_value());
    const eld::protocol::WorldSnapshot snapshot{
        .tick = 1,
        .players = {{1, {3207, 3277, 2}, eld::protocol::Facing::NorthWest}},
    };
    decoder.append(eld::protocol::encode(snapshot));
    const auto positionFrame = decoder.next();
    REQUIRE(positionFrame.has_value());
    const auto position = eld::protocol::decodeWorldSnapshot(*positionFrame);
    CHECK(position.players == snapshot.players);
}

TEST_CASE("Render-space facing turns a south-facing model to the expected axis") {
    constexpr auto quarterTurn = std::numbers::pi_v<float> / 2.0f;
    constexpr std::array<eld::math::Vec3, 4> expected{
        eld::math::Vec3{0.0f, 0.0f, 1.0f},
        eld::math::Vec3{1.0f, 0.0f, 0.0f},
        eld::math::Vec3{0.0f, 0.0f, -1.0f},
        eld::math::Vec3{-1.0f, 0.0f, 0.0f},
    };
    for (std::size_t turn = 0; turn < expected.size(); ++turn) {
        CAPTURE(turn);
        eld::render::Transform transform;
        transform.rotation.y = static_cast<float>(turn) * quarterTurn;
        const auto front = eld::render::buildModelMatrix(transform).transformPoint({0.0f, 0.0f, 1.0f});
        CHECK(front.x == Catch::Approx(expected[turn].x).margin(0.00001));
        CHECK(front.y == Catch::Approx(expected[turn].y).margin(0.00001));
        CHECK(front.z == Catch::Approx(expected[turn].z).margin(0.00001));
    }
}

TEST_CASE("OpenGL terrain picking keeps world directions when the camera rotates") {
    const TilePosition center{3232, 3232, 0};
    const TerrainOrigin origin{3200, 3200};
    const eld::graphics::TerrainPicker picker;

    eld::render::ModelResource terrain;
    for (const auto& direction : Directions) {
        addTerrainTile(terrain, 32 + direction.dx, 32 + direction.dy, 0.0f);
    }
    const std::array surfaces{eld::graphics::TerrainPickSurface{terrain, {}, 0}};
    auto camera = topDownCamera(32.5f, 10.0f, -32.5f);

    // At height 10 over flat ground, a 90-degree vertical FOV gives 30 pixels per tile.
    const auto checkDirections = [&](bool rotated) {
        for (const auto& direction : Directions) {
            CAPTURE(direction.name, rotated);
            const int screenX = rotated ? direction.dy : direction.dx;
            const int screenY = rotated ? direction.dx : -direction.dy;
            const auto picked = picker.pick(surfaces, camera, origin,
                400.0f + 30.0f * screenX, 300.0f + 30.0f * screenY);
            REQUIRE(picked.has_value());
            CHECK(*picked == offset(center, direction));
        }
    };

    checkDirections(false);
    camera.rotation.y = std::numbers::pi_v<float> / 2.0f;
    checkDirections(true);
}

TEST_CASE("Terrain picking clips intersections by camera forward depth") {
    const eld::graphics::TerrainPicker picker;
    auto camera = topDownCamera(0.5f, 10.0f, -0.5f);
    eld::render::ModelResource ground;
    eld::render::ModelResource clipped;
    addTerrainTile(ground, 0, 0, 0.0f);
    addTerrainTile(ground, 10, 0, 0.0f);
    addTerrainTile(clipped, 0, 0, 9.5f);
    addTerrainTile(clipped, 0, 0, 11.0f);
    const std::array surfaces{
        eld::graphics::TerrainPickSurface{clipped, {}, 1},
        eld::graphics::TerrainPickSurface{ground, {}, 0},
    };

    // A closer tile lies inside the near clip plane, and another is behind the eye.
    CHECK(picker.pick(surfaces, camera, {}, 400, 300) == TilePosition{0, 0, 0});
    CHECK_FALSE(picker.pick(std::span(surfaces).first(1), camera, {}, 400, 300));

    // The off-axis hit has forward depth 10 and ray length greater than 14.
    camera.farPlane = 10.5f;
    CHECK(picker.pick(surfaces, camera, {}, 700, 300) == TilePosition{10, 0, 0});
    camera.farPlane = 9.5f;
    CHECK_FALSE(picker.pick(surfaces, camera, {}, 700, 300));
    CHECK_FALSE(picker.pick(surfaces, camera, {}, 800, 300));
}

TEST_CASE("Terrain picking uses visible bridge decks and effective planes") {
    const eld::graphics::TerrainPicker picker;
    eld::render::Camera camera;
    camera.position = {0.5f, 3.0f, 0.5f};
    camera.rotation.x = -std::numbers::pi_v<float> / 4.0f;

    eld::render::ModelResource groundWithBridge;
    addTerrainTile(groundWithBridge, 0, 2, 0.0f);
    eld::render::ModelResource deck;
    addTerrainTile(deck, 0, 1, 1.0f);
    groundWithBridge.meshes.push_back(std::move(deck.meshes.front()));
    const std::array layers{0, 1};
    eld::render::ModelResource upperPlane;
    addTerrainTile(upperPlane, 0, 0, 2.0f);
    const std::array surfaces{
        eld::graphics::TerrainPickSurface{groundWithBridge, {}, 0, layers},
        eld::graphics::TerrainPickSurface{upperPlane, {}, 2},
    };

    // The raised bridge deck shares the ground mesh's effective plane.
    CHECK(picker.pick(std::span(surfaces).first(1), camera, {}, 400, 300) == TilePosition{0, 1, 0});
    const auto hit = picker.pickLayer(std::span(surfaces).first(1), camera, {}, 400, 300);
    REQUIRE(hit);
    CHECK(hit->sourcePlane == 1);
    CHECK(hit->worldPosition.x == Catch::Approx(0.5f));
    CHECK(hit->worldPosition.y == Catch::Approx(1.5f));
    CHECK(hit->worldPosition.z == Catch::Approx(1.0f));
    // When submitted, the nearer upper surface takes precedence.
    CHECK(picker.pick(surfaces, camera, {}, 400, 300) == TilePosition{0, 0, 2});
}

TEST_CASE("Terrain picking keeps half-open ownership across a rendered region seam") {
    const eld::graphics::TerrainPicker picker;
    eld::render::ModelResource west;
    eld::render::ModelResource east;
    addTerrainTile(west, 63, 13, 0.0f);
    addTerrainTile(east, 0, 13, 0.0f);
    const std::array surfaces{
        eld::graphics::TerrainPickSurface{west, {-64.0f, 0.0f, 0.0f}, 0},
        eld::graphics::TerrainPickSurface{east, {}, 0},
    };
    const TerrainOrigin origin{3264, 3200};
    const auto camera = topDownCamera(0.0f, 10.0f, -13.5f);

    CHECK(picker.pick(surfaces, camera, origin, 385, 300) == TilePosition{3263, 3213, 0});
    CHECK(picker.pick(surfaces, camera, origin, 415, 300) == TilePosition{3264, 3213, 0});
    CHECK(picker.pick(surfaces, camera, origin, 400, 300) == TilePosition{3264, 3213, 0});
    CHECK_FALSE(picker.pick(std::span(surfaces).first(1), camera, origin, 400, 300));
}
