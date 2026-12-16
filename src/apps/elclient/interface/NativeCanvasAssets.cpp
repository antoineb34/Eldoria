#include "image/title/TitleArchive.h"
#include "NativeCanvasAssets.h"

#include <algorithm>
#include <charconv>

#include "sprite/SpriteBuilder.h"

namespace eld::client {
namespace {

unsigned char spacingGlyph(NativeFace face, unsigned char character) {
    if (character == ' ') {
        return face == NativeFace::Fancy ? 'I' : 'i';
    }
    return character;
}

} // namespace

NativeCanvasAssets::NativeCanvasAssets(const eld::font::FontStore& fonts,
                                       const eld::assets::image::SpriteStore& sprites)
    : fonts_(fonts), sprites_(sprites) {}

std::shared_ptr<const eld::font::BitmapFont> NativeCanvasAssets::font(NativeFace face) const {
    return fonts_.read(eld::assets::image::TitleFontNames.at(static_cast<std::size_t>(face)));
}

int NativeCanvasAssets::textWidth(NativeFace face, std::string_view text) const {
    const auto snapshot = font(face);
    const auto& glyphs = snapshot->glyphs;
    int width = 0;
    for (const unsigned char character : text) {
        width += glyphs[spacingGlyph(face, character)].advance;
    }
    return width;
}

int NativeCanvasAssets::lineHeight(NativeFace face) const {
    return font(face)->lineHeight;
}

void NativeCanvasAssets::buildAtlas(CanvasRenderer& canvas, NativeFace face,
                                    std::shared_ptr<const eld::font::BitmapFont> snapshot) {
    const auto& glyphs = snapshot->glyphs;
    auto& atlas = atlases_[static_cast<std::size_t>(face)];
    constexpr int Columns = 16;
    int cellWidth = 1;
    int cellHeight = 1;
    for (const auto& glyph : glyphs) {
        cellWidth = std::max(cellWidth, static_cast<int>(glyph.width));
        cellHeight = std::max(cellHeight, static_cast<int>(glyph.height));
    }
    const auto width = static_cast<std::uint16_t>(Columns * (cellWidth + 1));
    const auto height = static_cast<std::uint16_t>(Columns * (cellHeight + 1));
    eld::graphics::RgbaImage image{width, height, {}};
    image.pixels.resize(static_cast<std::size_t>(width) * height);
    for (std::size_t index = 0; index < glyphs.size(); ++index) {
        const auto& glyph = glyphs[index];
        const int x = (index % Columns) * (cellWidth + 1);
        const int y = (index / Columns) * (cellHeight + 1);
        for (int dy = 0; dy < glyph.height; ++dy) {
            for (int dx = 0; dx < glyph.width; ++dx) {
                image.pixels[(y + dy) * width + x + dx] =
                    {255, 255, 255, glyph.alpha[dy * glyph.width + dx]};
            }
        }
        atlas.glyphs[index] = {static_cast<float>(x) / width, static_cast<float>(y) / height,
            static_cast<float>(x + glyph.width) / width, static_cast<float>(y + glyph.height) / height};
    }
    const auto texture = canvas.upload(image);
    if (atlas.texture) canvas.release(atlas.texture);
    atlas.texture = texture;
    atlas.font = std::move(snapshot);
}

void NativeCanvasAssets::drawLine(CanvasRenderer& canvas, NativeFace face, int x, int y,
                                  std::string_view text, std::uint32_t color) {
    auto& atlas = atlases_[static_cast<std::size_t>(face)];
    const auto snapshot = font(face);
    if (atlas.font != snapshot) buildAtlas(canvas, face, snapshot);
    const auto& glyphs = snapshot->glyphs;
    for (const unsigned char character : text) {
        const auto& glyph = glyphs[character];
        if (character != ' ' && glyph.width > 0 && glyph.height > 0) {
            canvas.draw({x + glyph.offsetX, y + glyph.offsetY, glyph.width, glyph.height},
                        atlas.texture, atlas.glyphs[character], color);
        }
        x += glyphs[spacingGlyph(face, character)].advance;
    }
}

void NativeCanvasAssets::text(CanvasRenderer& canvas, NativeFace face, int x, int y,
                              std::string_view text, std::uint32_t color, bool shadow) {
    if (shadow) {
        drawLine(canvas, face, x + 1, y + 1, text, 0x000000ff);
    }
    drawLine(canvas, face, x, y, text, color);
}

void NativeCanvasAssets::sprite(CanvasRenderer& canvas, std::string_view group,
                                std::uint16_t frame, int x, int y, std::uint32_t color, bool mirror) {
    auto key = std::pair{std::string(group), frame};
    auto found = spriteTextures_.find(key);
    if (found == spriteTextures_.end()) {
        Sprite sprite{};
        if (const auto image = sprites_.find(group, frame)) {
            const auto pixels = eld::graphics::SpriteBuilder{}.build(*image, frame);
            sprite = {canvas.upload(pixels), static_cast<int>(pixels.width), static_cast<int>(pixels.height)};
        }
        found = spriteTextures_.emplace(std::move(key), sprite).first;
    }
    const auto& sprite = found->second;
    const auto region = mirror ? TextureRegion{1.0f, 0.0f, 0.0f, 1.0f} : TextureRegion{};
    canvas.draw({x, y, sprite.width, sprite.height}, sprite.texture, region, color);
}

void NativeCanvasAssets::damageHitmark(CanvasRenderer& canvas, int x, int y, std::string_view amount) {
    constexpr std::string_view Group = "hitmarks.dat";
    constexpr std::uint16_t RedFrame = 1;
    const auto& image = sprites_.read(Group)->indexed;
    sprite(canvas, Group, RedFrame, x - image.canvasWidth / 2, y - image.canvasHeight / 2);

    constexpr auto Face = NativeFace::Small;
    text(canvas, Face, x - textWidth(Face, amount) / 2, y + 3 - lineHeight(Face), amount, 0xffffffff, true);
}

void NativeCanvasAssets::reloadSprites(CanvasRenderer& canvas) {
    for (const auto& entry : spriteTextures_) canvas.release(entry.second.texture);
    spriteTextures_.clear();
}

void NativeCanvasAssets::widgetSprite(CanvasRenderer& canvas, std::string_view reference, int x, int y) {
    const auto comma = reference.find(',');
    if (comma == std::string_view::npos) {
        return;
    }
    std::uint16_t frame = 0;
    const auto* end = reference.data() + reference.size();
    const auto value = std::from_chars(reference.data() + comma + 1, end, frame);
    if (value.ec == std::errc{} && value.ptr == end) {
        sprite(canvas, std::string(reference.substr(0, comma)) + ".dat", frame, x, y);
    }
}

} // namespace eld::client
