#include "texture/TextureBuilder.h"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <numbers>

#include "cache/Cache.h"
#include "interface/ClassicMinimap.h"
#include "render/camera/Camera.h"
#include "sprite/SpriteStore.h"

using namespace eld::client;
using eld::world::TilePosition;

TEST_CASE("Classic minimap projects against render camera heading and round trips tile centers") {
    eld::render::Camera camera;
    const TilePosition player{3232, 3232, 1};
    const auto north = TilePosition{3232, 3234, 1};
    const auto east = TilePosition{3234, 3232, 1};
    const auto west = TilePosition{3230, 3232, 1};
    const auto upX = ClassicMinimap::CenterX;
    const auto upY = ClassicMinimap::CenterY - 8;

    const auto northUp = ClassicMinimapProjection::fromCamera(player, {0.5f, 0.5f}, camera);
    CHECK(northUp.destination(upX, upY) == north);
    CHECK(northUp.destination(upX + 8, ClassicMinimap::CenterY) == east);

    camera.rotation.y = std::numbers::pi_v<float> / 2.0f;
    const auto westUp = ClassicMinimapProjection::fromCamera(player, {0.5f, 0.5f}, camera);
    CHECK(westUp.destination(upX, upY) == west);
    CHECK(westUp.destination(upX + 8, ClassicMinimap::CenterY) == north);

    for (const auto yaw : {0.0f, 0.37f, 1.57f, 3.14f, -1.57f}) {
        camera.rotation = {-0.8f, yaw, 0.0f};
        const auto projection = ClassicMinimapProjection::fromCamera(player, {0.27f, 0.83f}, camera);
        for (const auto tile : std::array{north, east, west, TilePosition{3226, 3237, 1}}) {
            const auto pixel = projection.projectTile(tile);
            CHECK(projection.destination(std::lround(pixel.x), std::lround(pixel.y)) == tile);
        }
    }
}

TEST_CASE("Classic minimap uses half-open absolute tiles at seams") {
    const auto x = ClassicMinimap::CenterX;
    const auto y = ClassicMinimap::CenterY;
    const ClassicMinimapProjection eastSeam{{3263, 3295, 2}, {0.75f, 0.75f}};
    CHECK(eastSeam.destination(x, y) == TilePosition{3263, 3295, 2});
    CHECK(eastSeam.destination(x + 1, y - 1) == TilePosition{3264, 3296, 2});

    const ClassicMinimapProjection southwest{{0, 0, 0}, {0.125f, 0.125f}};
    CHECK(southwest.destination(x - 1, y + 1) == TilePosition{-1, -1, 0});
}

TEST_CASE("Classic minimap derives separate cache openings and excludes transparent frame corners") {
    using Aperture = ClassicMinimap::Aperture;
    const auto width = ClassicMinimap::Width;
    const auto height = ClassicMinimap::Height;
    const auto center = width * ClassicMinimap::CenterY + ClassicMinimap::CenterX;
    const auto compass = width * 16 + 16;
    eld::image::RgbaImage frame{width, height,
        std::vector<eld::image::Rgba>(width * height, {64, 64, 64, 255})};
    for (const int index : {center, center + width, compass, compass - 1, 0}) {
        frame.pixels[index].alpha = 0;
    }
    const auto texture = eld::render::Texture::create(width, height, {frame.bytes().begin(), frame.bytes().end()});
    const auto mask = ClassicMinimap::maskFromFrame(*texture);
    CHECK(mask[center] == Aperture::Map);
    CHECK(mask[center + width] == Aperture::Map);
    CHECK(mask[compass] == Aperture::Compass);
    CHECK(mask[compass - 1] == Aperture::Compass);
    CHECK(mask[center + 1] == Aperture::Frame);
    CHECK(mask[0] == Aperture::Frame);
}

TEST_CASE("Classic minimap hit tests the last presented cache aperture at drawable scale") {
    const auto* path = std::getenv("ELDORIA_MINIMAP_TEST_CACHE");
    if (!path) {
        SKIP("Set ELDORIA_MINIMAP_TEST_CACHE to the native review cache");
    }
    const eld::cache::Cache cache(path);
    const eld::sprite::SpriteStore sprites(cache, eld::sprite::SpriteArchive::Media);
    ClassicMinimap minimap(sprites);
    constexpr int AtlasSize = 128;
    eld::graphics::ClassicMinimapMap map{{3216, 3216}, {AtlasSize, AtlasSize,
        std::vector<eld::image::Rgba>(AtlasSize * AtlasSize, {40, 80, 20, 255})}, {}};
    // The tile immediately west of the player is missing.
    for (int y = 60; y < 64; ++y) {
        for (int x = 60; x < 64; ++x) {
            map.image.pixels[y * AtlasSize + x] = {};
        }
    }

    const ClassicMinimapProjection projection{{3232, 3232, 0}, {0.5f, 0.5f}};
    const ClassicLayout layout;
    CanvasTransform transform;
    transform.resize(765, 503, 1530, 1006);
    const auto bounds = transform.drawable(layout.minimap);
    REQUIRE(minimap.prepare(&map, projection, bounds));
    CHECK_FALSE(minimap.prepare(&map, projection, bounds));
    const auto point = [&](int x, int y) {
        return transform.windowToDrawable({float(layout.minimap.x + x), float(layout.minimap.y + y)});
    };
    CHECK(minimap.destination(point(102, 79), bounds) == TilePosition{3233, 3232, 0});
    CHECK_FALSE(minimap.destination(point(94, 79), bounds));
    CHECK_FALSE(minimap.destination(point(16, 16), bounds));
    CHECK_FALSE(minimap.destination(point(9, 108), bounds));

    minimap.invalidate();
    CHECK_FALSE(minimap.destination(point(98, 79), bounds));
    transform.resize(720, 460, 720, 460);
    const auto smaller = transform.drawable(layout.minimap);
    REQUIRE(minimap.prepare(&map, projection, smaller));
    const InterfacePoint center{
        smaller.x + (98.5f * smaller.width / ClassicMinimap::Width),
        smaller.y + (79.5f * smaller.height / ClassicMinimap::Height),
    };
    CHECK(minimap.destination(center, smaller) == TilePosition{3232, 3232, 0});
    CHECK_FALSE(minimap.destination(center, bounds));
}

TEST_CASE("The native walk flag follows rotation and region seams and clears without player motion") {
    const auto* path = std::getenv("ELDORIA_MINIMAP_TEST_CACHE");
    if (!path) {
        SKIP("Set ELDORIA_MINIMAP_TEST_CACHE to the native review cache");
    }
    const eld::cache::Cache cache(path);
    const eld::sprite::SpriteStore sprites(cache, eld::sprite::SpriteArchive::Media);
    const auto flag = eld::graphics::TextureBuilder{}.build(sprites.data("mapmarker.dat"));
    std::size_t redOffset = 0;
    for (; redOffset < flag->rgba.size() / 4; ++redOffset) {
        const auto pixel = eld::image::Rgba::fromBytes(&flag->rgba[redOffset * 4]);
        if (pixel.alpha && pixel.red > 100 && pixel.red > pixel.green * 2 && pixel.red > pixel.blue * 2) break;
    }
    REQUIRE(redOffset < flag->rgba.size() / 4);
    const auto red = eld::image::Rgba::fromBytes(&flag->rgba[redOffset * 4]);
    const int dx = int(redOffset % flag->width) - int(flag->width) / 2;
    const int dy = int(redOffset / flag->width) - int(flag->height) / 2;

    ClassicMinimap minimap(sprites);
    constexpr int AtlasSize = 512;
    constexpr eld::image::Rgba Floor{40, 80, 20, 255};
    eld::graphics::ClassicMinimapMap map{{3200, 3200}, {AtlasSize, AtlasSize,
        std::vector<eld::image::Rgba>(AtlasSize * AtlasSize, Floor)}, {}};
    const auto bounds = ClassicLayout{}.minimap;
    const TilePosition target{3265, 3238, 0};
    const auto pixel = [&](int x, int y) {
        return minimap.image().pixels.at((y + dy) * ClassicMinimap::Width + x + dx);
    };

    const ClassicMinimapProjection initial{{3263, 3232, 0}, {0.5f, 0.5f}};
    REQUIRE(minimap.prepare(&map, initial, bounds));
    REQUIRE(minimap.prepare(&map, initial, bounds, target));
    CHECK(pixel(106, 55).red == red.red);
    CHECK_FALSE(minimap.prepare(&map, initial, bounds, target));

    const ClassicMinimapProjection acrossSeam{{3264, 3232, 0}, {0.5f, 0.5f}, 0.0, 1.0};
    map.origin.x = 3232;
    minimap.invalidate();
    REQUIRE(minimap.prepare(&map, acrossSeam, bounds, target));
    CHECK(pixel(122, 83).red == red.red);
    REQUIRE(minimap.prepare(&map, acrossSeam, bounds));
    CHECK(pixel(122, 83).red == Floor.red);
    CHECK_FALSE(minimap.prepare(&map, acrossSeam, bounds, TilePosition{3265, 3238, 1}));
}
