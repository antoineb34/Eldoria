#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>

#include "CanvasRenderer.h"
#include "font/FontStore.h"
#include "image/sprite/SpriteStore.h"

namespace eld::client {

enum class NativeFace : std::uint8_t { Small, Plain, Bold, Fancy };

class NativeCanvasAssets {
public:
    NativeCanvasAssets(const eld::font::FontStore& fonts,
                       const eld::assets::image::SpriteStore& sprites);

    int textWidth(NativeFace face, std::string_view text) const;
    int lineHeight(NativeFace face) const;
    void text(CanvasRenderer& canvas, NativeFace face, int x, int y, std::string_view text,
              std::uint32_t color, bool shadow = false);
    void sprite(CanvasRenderer& canvas, std::string_view group, std::uint16_t frame,
                int x, int y, std::uint32_t color = 0xffffffff, bool mirror = false);
    void damageHitmark(CanvasRenderer& canvas, int x, int y, std::string_view amount);
    void reloadSprites(CanvasRenderer& canvas);
    void widgetSprite(CanvasRenderer& canvas, std::string_view reference, int x, int y);

private:
    struct Sprite {
        GLuint texture;
        int width;
        int height;
    };

    struct FontAtlas {
        GLuint texture = 0;
        std::shared_ptr<const eld::font::BitmapFont> font;
        std::array<TextureRegion, 256> glyphs{};
    };

    std::shared_ptr<const eld::font::BitmapFont> font(NativeFace face) const;
    void buildAtlas(CanvasRenderer& canvas, NativeFace face, std::shared_ptr<const eld::font::BitmapFont> font);
    void drawLine(CanvasRenderer& canvas, NativeFace face, int x, int y,
                  std::string_view text, std::uint32_t color);

    const eld::font::FontStore& fonts_;
    const eld::assets::image::SpriteStore& sprites_;
    std::array<FontAtlas, 4> atlases_;
    std::map<std::pair<std::string, std::uint16_t>, Sprite> spriteTextures_;
};

} // namespace eld::client
