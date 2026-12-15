#pragma once

#include <array>
#include <optional>
#include <utility>
#include <vector>

#include "ClassicLayout.h"
#include "image/RgbaImage.h"
#include "render/texture/Texture.h"
#include "map/ClassicMinimapMap.h"
#include "world/Position.h"

namespace eld::render { struct Camera; }
namespace eld::sprite { class SpriteStore; }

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
    static Mask maskFromFrame(const eld::render::Texture& frame);

    explicit ClassicMinimap(const eld::sprite::SpriteStore& sprites);

    // Returns true when the logical image changed and needs uploading.
    bool prepare(const eld::graphics::ClassicMinimapMap* map,
                 std::optional<ClassicMinimapProjection> projection, InterfaceRect drawable,
                 std::optional<eld::world::TilePosition> walkingDestination = std::nullopt);
    void invalidate();
    const eld::image::RgbaImage& image() const { return image_; }
    std::optional<eld::world::TilePosition> destination(InterfacePoint point, InterfaceRect drawable) const;

private:
    void compose(const eld::graphics::ClassicMinimapMap* map, const ClassicMinimapProjection& projection);
    void drawIcons(const eld::graphics::ClassicMinimapMap& map, const ClassicMinimapProjection& projection);
    void drawMapSprite(const eld::render::Texture& sprite, int centerX, int centerY);

    const eld::sprite::SpriteStore& sprites_;
    Mask mask_{};
    std::shared_ptr<const eld::render::Texture> compass_;
    std::shared_ptr<const eld::render::Texture> flag_;
    std::vector<std::shared_ptr<const eld::render::Texture>> iconSprites_;
    eld::image::RgbaImage image_;
    std::optional<ClassicMinimapProjection> projection_;
    std::optional<std::pair<int, int>> flagPixel_;
    std::optional<InterfaceRect> presented_;
    bool dirty_ = true;
};

} // namespace eld::client
