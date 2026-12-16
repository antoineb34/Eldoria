#pragma once

#include <array>
#include <optional>
#include <utility>
#include <vector>

#include "ClassicLayout.h"
#include "image/RgbaImage.h"
#include "map/ClassicMinimapMap.h"
#include "world/Position.h"

namespace eld::render { struct Camera; }
namespace eld::assets::image { class SpriteStore; }

namespace eld::client {

struct ClassicMinimapProjection {
    eld::world::TilePosition tile;
    eld::world::TileLocalPosition local;
    // Horizontal camera-right in east/north. Forward is the perpendicular.
    double rightEast = 1.0;
    double rightNorth = 0.0;

    static ClassicMinimapProjection fromCamera(eld::world::TilePosition tile,
                                               eld::world::TileLocalPosition local,
                                               const eld::render::Camera& camera);
    eld::world::TilePosition destination(int x, int y) const;
    InterfacePoint projectTile(eld::world::TilePosition position) const;
    bool operator==(const ClassicMinimapProjection&) const = default;
};

class ClassicMinimap {
public:
    static constexpr int Width = ClassicLayout::MinimapWidth;
    static constexpr int Height = ClassicLayout::MinimapHeight;
    static constexpr int CenterX = 98;
    static constexpr int CenterY = 79;

    enum class Aperture { Frame, Map, Compass };
    using Mask = std::array<Aperture, Width * Height>;
    static Mask maskFromFrame(const eld::graphics::RgbaImage& frame);

    explicit ClassicMinimap(const eld::assets::image::SpriteStore& sprites);

    // Returns true when the logical image changed and needs uploading.
    bool prepare(const eld::graphics::ClassicMinimapMap* map,
                 std::optional<ClassicMinimapProjection> projection, InterfaceRect drawable,
                 std::optional<eld::world::TilePosition> walkingDestination = std::nullopt);
    void invalidate();
    void reloadSprites();
    const eld::graphics::RgbaImage& image() const { return image_; }
    std::optional<eld::world::TilePosition> destination(InterfacePoint point, InterfaceRect drawable) const;

private:
    void compose(const eld::graphics::ClassicMinimapMap* map, const ClassicMinimapProjection& projection);
    void drawIcons(const eld::graphics::ClassicMinimapMap& map, const ClassicMinimapProjection& projection);
    void drawMapSprite(const eld::graphics::RgbaImage& sprite, int centerX, int centerY);

    const eld::assets::image::SpriteStore& sprites_;
    Mask mask_{};
    std::optional<eld::graphics::RgbaImage> compass_;
    std::optional<eld::graphics::RgbaImage> flag_;
    std::vector<std::optional<eld::graphics::RgbaImage>> iconSprites_;
    eld::graphics::RgbaImage image_;
    std::optional<ClassicMinimapProjection> projection_;
    std::optional<std::pair<int, int>> flagPixel_;
    std::optional<InterfaceRect> presented_;
    bool dirty_ = true;
};

} // namespace eld::client
