#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <variant>
#include "image/RgbaImage.h"
#include "image/sprite/SpriteStore.h"
#include "image/texture/TextureStore.h"

namespace eld::forge {

struct StagedInput;

struct TextureTarget {
    assets::image::TextureId id;
    bool operator==(const TextureTarget&) const = default;
};

struct SpriteTarget {
    assets::image::SpriteArchive archive;
    std::uint16_t member;
    std::uint16_t frame;
    bool operator==(const SpriteTarget&) const = default;
};

// The title archive has one separately encoded JPEG background.
struct TitleBackground {
    bool operator==(const TitleBackground&) const = default;
};

struct NewTexture {
    bool operator==(const NewTexture&) const = default;
};

struct NewSprite {
    assets::image::SpriteArchive archive;
    std::string name;
    bool operator==(const NewSprite&) const = default;
};

using ImageDestination = std::variant<std::monostate, NewTexture, NewSprite>;

struct BlankImage {
    std::uint32_t width;
    std::uint32_t height;
    graphics::Rgba fill;
    ImageDestination destination;
    bool operator==(const BlankImage&) const = default;
};

struct ImportedImage {
    std::filesystem::path file;
    ImageDestination destination;
    std::shared_ptr<const StagedInput> input{};
    bool operator==(const ImportedImage& other) const;
};

using ImageTarget = std::variant<TextureTarget, SpriteTarget, TitleBackground, BlankImage, ImportedImage>;

}
