#pragma once

#include <optional>
#include <string>
#include <variant>

#include "image/RgbaImage.h"
#include "image/texture/TextureStore.h"
#include "math/Vec3.h"
#include "model/document/Types.h"
#include "render/texture/Sampler.h"

namespace eld::graphics::model {

enum class OpacityMode { Opaque, Mask, Blend };
enum class AddressMode { Clamp, Repeat };

struct TextureSampling {
    AddressMode u = AddressMode::Clamp;
    AddressMode v = AddressMode::Repeat;
    bool linear = false;

    std::optional<render::TextureFilter> minification;
    render::MipmapFilter mipmap = render::MipmapFilter::None;

    bool operator==(const TextureSampling&) const = default;
};

struct Texture {
    Id id;
    std::string name;
    std::variant<assets::image::TextureId, RgbaImage> source;
    TextureSampling sampling;
};

struct Material {
    Id id;
    std::string name;
    math::Vec3 color{1, 1, 1};
    double opacity = 1;
    double metallic = 0;
    double roughness = 1;
    math::Vec3 emissive{};
    std::optional<Id> baseColorTexture;
    std::optional<Id> normalTexture;
    Shading shading = Shading::Smooth;
    OpacityMode opacityMode = OpacityMode::Opaque;
    double alphaCutoff = 0.5;
    bool doubleSided = false;
    // Exact packed HSL survives a no-op round trip, including ambiguous RGB.
    // The compiler uses it only while color still matches its RGB expansion.
    std::optional<std::uint16_t> nativeColor;
};

}
