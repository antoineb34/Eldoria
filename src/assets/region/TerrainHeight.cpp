#include "region/TerrainHeight.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "region/Region.h"

namespace eld::assets::region {

namespace {

int classicNoise(int x, int y) {
    std::int32_t n = static_cast<std::int32_t>(x + y * 57);

    n = static_cast<std::int32_t>(
        (static_cast<std::uint32_t>(n) << 13) ^
        static_cast<std::uint32_t>(n)
    );

    const std::uint32_t un = static_cast<std::uint32_t>(n);

    const std::uint32_t hashed =
        (un * (un * un * 15731u + 789221u) + 1376312589u) &
        0x7fffffffu;

    return static_cast<int>((hashed >> 19) & 0xFFu);
}

int classicSmoothNoise(int x, int y) {
    const int corners =
        classicNoise(x - 1, y - 1) +
        classicNoise(x + 1, y - 1) +
        classicNoise(x - 1, y + 1) +
        classicNoise(x + 1, y + 1);

    const int sides =
        classicNoise(x - 1, y) +
        classicNoise(x + 1, y) +
        classicNoise(x, y - 1) +
        classicNoise(x, y + 1);

    return corners / 16 + sides / 8 + classicNoise(x, y) / 4;
}

int classicInterpolate(int a, int b, int fraction, int scale) {
    int cosine = 65536 - static_cast<int>(
        std::cos(
            static_cast<double>(fraction) *
            3.14159265358979323846 /
            static_cast<double>(scale)
        ) * 65536.0
    );

    cosine >>= 1;

    return ((a * (65536 - cosine)) >> 16) +
           ((b * cosine) >> 16);
}

int classicInterpolatedNoise(int x, int y, int scale) {
    const int scaledX = x / scale;
    const int scaledY = y / scale;

    const int localX = x & (scale - 1);
    const int localY = y & (scale - 1);

    const int a = classicInterpolate(
        classicSmoothNoise(scaledX, scaledY),
        classicSmoothNoise(scaledX + 1, scaledY),
        localX,
        scale
    );

    const int b = classicInterpolate(
        classicSmoothNoise(scaledX, scaledY + 1),
        classicSmoothNoise(scaledX + 1, scaledY + 1),
        localX,
        scale
    );

    return classicInterpolate(a, b, localY, scale);
}

int generatedHeight(int worldX, int worldY) {
    const int x = worldX + 932731;
    const int y = worldY + 556238;

    int height =
        classicInterpolatedNoise(x + 45365, y + 91923, 4) - 128;

    height +=
        (classicInterpolatedNoise(x + 10294, y + 37821, 2) - 128) >> 1;

    height +=
        (classicInterpolatedNoise(x, y, 1) - 128) >> 2;

    height = static_cast<int>(
        static_cast<double>(height) * 0.3
    ) + 35;

    return std::clamp(height, 10, 60);
}

} // namespace

int generatedTerrainHeight(std::uint16_t regionId, std::size_t x, std::size_t y) {
    const int worldX = static_cast<int>((regionId >> 8) * eld::assets::region::Region::Size + x);
    const int worldY = static_cast<int>((regionId & 0xffu) * eld::assets::region::Region::Size + y);
    return -generatedHeight(worldX, worldY) * HeightScale;
}

std::optional<std::uint8_t> explicitHeightStep(int height, int lowerHeight)
{
    const auto delta = std::int64_t{lowerHeight} - height;
    if (delta < 0 || delta > 255 * HeightScale || delta % HeightScale != 0 ||
        delta == HeightScale) {
        return std::nullopt;
    }
    return static_cast<std::uint8_t>(delta / HeightScale);
}

} // namespace eld::assets::region
