#include "ClassicMinimap.h"

#include <algorithm>
#include <cmath>

#include "render/camera/LitWorldCamera.h"
#include "sprite/SpriteStore.h"
#include "texture/TextureBuilder.h"

namespace eld::client {
namespace {

constexpr int CompassCenter = 16;
constexpr double PixelsPerTile = eld::graphics::ClassicMinimapPixelsPerTile;

struct EastNorth {
    double east;
    double north;
};

EastNorth offset(const ClassicMinimapProjection& projection, double right, double down) {
    return {right * projection.rightEast + down * projection.rightNorth,
            right * projection.rightNorth - down * projection.rightEast};
}

EastNorth worldAt(const ClassicMinimapProjection& projection, int x, int y) {
    const auto delta = offset(projection, (x - ClassicMinimap::CenterX) / PixelsPerTile,
                              (y - ClassicMinimap::CenterY) / PixelsPerTile);
    return {projection.tile.x + double(projection.local.x) + delta.east,
            projection.tile.y + double(projection.local.y) + delta.north};
}

const eld::image::Rgba* pixelAt(const eld::image::RgbaImage& image, int x, int y) {
    if (x < 0 || x >= static_cast<int>(image.width) || y < 0 || y >= static_cast<int>(image.height)) {
        return nullptr;
    }
    return &image.pixels[static_cast<std::size_t>(y) * image.width + x];
}

} // namespace

ClassicMinimapProjection ClassicMinimapProjection::fromCamera(
    eld::world::TilePosition tile, eld::world::TileLocalPosition local, const eld::render::Camera& camera) {
    const auto basis = eld::render::opengl::buildLitWorldCamera(camera);
    return {tile, local, basis.right.x, -basis.right.z};
}

eld::world::TilePosition ClassicMinimapProjection::destination(int x, int y) const {
    const auto sample = worldAt(*this, x, y);
    return {static_cast<int>(std::floor(sample.east)), static_cast<int>(std::floor(sample.north)), tile.plane};
}

InterfacePoint ClassicMinimapProjection::projectTile(eld::world::TilePosition position) const {
    const double east = (position.x - tile.x + 0.5 - local.x) * PixelsPerTile;
    const double north = (position.y - tile.y + 0.5 - local.y) * PixelsPerTile;
    return {static_cast<float>(ClassicMinimap::CenterX + east * rightEast + north * rightNorth),
            static_cast<float>(ClassicMinimap::CenterY + east * rightNorth - north * rightEast)};
}

ClassicMinimap::Mask ClassicMinimap::maskFromFrame(const eld::render::Texture& frame) {
    Mask mask{};
    if (frame.width != Width || frame.height != Height || frame.rgba.size() != mask.size() * 4) {
        return mask;
    }

    const auto markOpening = [&](int x, int y, Aperture aperture) {
        std::vector<int> pending;
        const auto enqueue = [&](int index) {
            if (mask[index] == Aperture::Frame && frame.rgba[index * 4 + 3] == 0) {
                mask[index] = aperture;
                pending.push_back(index);
            }
        };
        enqueue(y * Width + x);
        for (std::size_t i = 0; i < pending.size(); ++i) {
            const int index = pending[i];
            const int column = index % Width;
            if (column > 0) enqueue(index - 1);
            if (column + 1 < Width) enqueue(index + 1);
            if (index >= Width) enqueue(index - Width);
            if (index + Width < Width * Height) enqueue(index + Width);
        }
    };
    markOpening(CenterX, CenterY, Aperture::Map);
    markOpening(CompassCenter, CompassCenter, Aperture::Compass);
    return mask;
}

ClassicMinimap::ClassicMinimap(const eld::sprite::SpriteStore& sprites)
    : sprites_(sprites), iconSprites_(sprites.countFrames("mapfunction.dat")),
      image_{Width, Height, std::vector<eld::image::Rgba>(Width * Height)} {
    if (sprites.contains("mapback.dat")) {
        mask_ = maskFromFrame(*eld::graphics::TextureBuilder{}.build(sprites.data("mapback.dat")));
    }
    if (sprites.contains("compass.dat")) {
        compass_ = eld::graphics::TextureBuilder{}.build(sprites.data("compass.dat"));
    }
    if (sprites.contains("mapmarker.dat")) {
        flag_ = eld::graphics::TextureBuilder{}.build(sprites.data("mapmarker.dat"));
    }
}

bool ClassicMinimap::prepare(const eld::graphics::ClassicMinimapMap* map,
                             std::optional<ClassicMinimapProjection> projection, InterfaceRect drawable,
                             std::optional<eld::world::TilePosition> walkingDestination) {
    if (!map) {
        projection.reset();
    }
    presented_ = projection ? std::optional{drawable} : std::nullopt;
    std::optional<std::pair<int, int>> flagPixel;
    if (flag_ && projection && walkingDestination && walkingDestination->plane == projection->tile.plane) {
        const auto center = projection->projectTile(*walkingDestination);
        flagPixel.emplace(std::lround(center.x), std::lround(center.y));
    }
    if (!dirty_ && projection == projection_ && flagPixel == flagPixel_) {
        return false;
    }
    dirty_ = false;
    projection_ = projection;
    flagPixel_ = flagPixel;
    const ClassicMinimapProjection northUp{};
    compose(projection ? map : nullptr, projection.value_or(northUp));
    return true;
}

void ClassicMinimap::invalidate() {
    dirty_ = true;
    presented_.reset();
}

void ClassicMinimap::compose(const eld::graphics::ClassicMinimapMap* map,
                             const ClassicMinimapProjection& projection) {
    std::fill(image_.pixels.begin(), image_.pixels.end(), eld::image::Rgba{});
    for (int y = 0; y < Height; ++y) {
        for (int x = 0; x < Width; ++x) {
            const auto index = y * Width + x;
            if (map && mask_[index] == Aperture::Map) {
                const auto sample = worldAt(projection, x, y);
                const auto column = static_cast<int>(std::floor((sample.east - map->origin.x) * PixelsPerTile));
                const auto row = static_cast<int>(map->image.height) - 1 -
                    static_cast<int>(std::floor((sample.north - map->origin.y) * PixelsPerTile));
                if (const auto* pixel = pixelAt(map->image, column, row)) {
                    image_.pixels[index] = *pixel;
                }
            } else if (compass_ && mask_[index] == Aperture::Compass) {
                const auto delta = offset(projection, x - CompassCenter, y - CompassCenter);
                const auto column = static_cast<int>(std::floor(compass_->width * 0.5 + delta.east));
                const auto row = static_cast<int>(std::floor(compass_->height * 0.5 - delta.north));
                if (column >= 0 && column < static_cast<int>(compass_->width)
                    && row >= 0 && row < static_cast<int>(compass_->height)) {
                    image_.pixels[index] = eld::image::Rgba::fromBytes(
                        &compass_->rgba[(row * compass_->width + column) * 4]);
                }
            }
        }
    }
    if (!map) {
        return;
    }

    drawIcons(*map, projection);
    if (flagPixel_) {
        drawMapSprite(*flag_, flagPixel_->first, flagPixel_->second);
    }
    for (int y = CenterY - 1; y <= CenterY + 1; ++y) {
        for (int x = CenterX - 1; x <= CenterX + 1; ++x) {
            const auto index = y * Width + x;
            if (mask_[index] == Aperture::Map && image_.pixels[index].alpha) {
                image_.pixels[index] = {255, 255, 255, 255};
            }
        }
    }
}

void ClassicMinimap::drawIcons(const eld::graphics::ClassicMinimapMap& map,
                              const ClassicMinimapProjection& projection) {
    for (const auto& icon : map.icons) {
        if (icon.spriteId >= iconSprites_.size()) {
            continue;
        }
        auto& sprite = iconSprites_[icon.spriteId];
        if (!sprite) {
            sprite = eld::graphics::TextureBuilder{}.build(sprites_.data("mapfunction.dat"), icon.spriteId);
        }
        const auto center = projection.projectTile(icon.tile);
        drawMapSprite(*sprite, std::lround(center.x), std::lround(center.y));
    }
}

void ClassicMinimap::drawMapSprite(const eld::render::Texture& sprite, int centerX, int centerY) {
    const int width = static_cast<int>(sprite.width);
    const int height = static_cast<int>(sprite.height);
    const int left = centerX - width / 2;
    const int top = centerY - height / 2;
    const int right = std::min(Width, left + width);
    const int bottom = std::min(Height, top + height);
    for (int y = std::max(0, top); y < bottom; ++y) {
        for (int x = std::max(0, left); x < right; ++x) {
            const auto index = y * Width + x;
            if (mask_[index] != Aperture::Map || !image_.pixels[index].alpha) {
                continue;
            }
            const auto pixel = eld::image::Rgba::fromBytes(&sprite.rgba[((y - top) * width + x - left) * 4]);
            if (pixel.alpha) {
                image_.pixels[index] = pixel;
            }
        }
    }
}

std::optional<eld::world::TilePosition> ClassicMinimap::destination(
    InterfacePoint point, InterfaceRect drawable) const {
    if (!projection_ || presented_ != drawable || !drawable.contains(point)) {
        return std::nullopt;
    }
    // Choose the same logical texel as nearest-neighbour rendering at this drawable pixel.
    const auto x = static_cast<int>((std::floor(point.x) + 0.5 - drawable.x) * Width / drawable.width);
    const auto y = static_cast<int>((std::floor(point.y) + 0.5 - drawable.y) * Height / drawable.height);
    const auto index = y * Width + x;
    if (mask_[index] != Aperture::Map || !image_.pixels[index].alpha) {
        return std::nullopt;
    }
    return projection_->destination(x, y);
}

} // namespace eld::client
