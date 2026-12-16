#include "ItemIconRenderer.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

#include "appearance/ItemAppearanceBuilder.h"
#include "model/ModelBuilder.h"
#include "render/backend/software/SoftwareRenderer.h"

namespace eld::client {
namespace {

constexpr int IconSize = 32;
constexpr float AngleScale = std::numbers::pi_v<float> / 1024.0f;

void lightIcon(eld::math::Vec4& color, float brightness) {
    const float lightness = (std::max({color.x, color.y, color.z}) +
                             std::min({color.x, color.y, color.z})) * 0.5f;
    const float lit = std::clamp(lightness * brightness / 128.0f, 2.0f / 128.0f, 126.0f / 128.0f);
    const float range = 1.0f - std::abs(2.0f * lightness - 1.0f);
    const float saturationScale = range > 0.0f ? (1.0f - std::abs(2.0f * lit - 1.0f)) / range : 0.0f;
    color.x = std::clamp(lit + (color.x - lightness) * saturationScale, 0.0f, 1.0f);
    color.y = std::clamp(lit + (color.y - lightness) * saturationScale, 0.0f, 1.0f);
    color.z = std::clamp(lit + (color.z - lightness) * saturationScale, 0.0f, 1.0f);
}

void drawOutline(eld::graphics::RgbaImage& image) {
    if (image.pixels.empty()) {
        return;
    }
    const auto pixels = image.pixels;
    for (int y = 0; y < IconSize; ++y) {
        for (int x = 0; x < IconSize; ++x) {
            const int index = y * IconSize + x;
            if (pixels[index].alpha != 0) {
                continue;
            }
            if ((x > 0 && pixels[index - 1].alpha != 0) ||
                (x + 1 < IconSize && pixels[index + 1].alpha != 0) ||
                (y > 0 && pixels[index - IconSize].alpha != 0) ||
                (y + 1 < IconSize && pixels[index + IconSize].alpha != 0)) {
                image.pixels[index] = {0, 0, 1, 255};
            }
        }
    }
}

void drawShadow(eld::graphics::RgbaImage& image) {
    if (image.pixels.empty()) {
        return;
    }
    for (int y = IconSize - 1; y > 0; --y) {
        for (int x = IconSize - 1; x > 0; --x) {
            const int index = y * IconSize + x;
            if (image.pixels[index].alpha == 0 && image.pixels[index - IconSize - 1].alpha != 0) {
                image.pixels[index] = {48, 32, 32, 255};
            }
        }
    }
}

} // namespace

ItemIconRenderer::ItemIconRenderer(const eld::item::ItemStore& items,
                                   const eld::assets::model::ModelStore& models,
                                   eld::graphics::TextureLibrary& textures)
    : items_(items), models_(models), textures_(textures) {}

std::uint16_t ItemIconRenderer::visualItem(std::uint16_t itemId, std::uint32_t quantity) const {
    const auto itemOwner = items_.read(itemId);
    const auto& item = *itemOwner;
    std::uint16_t visualId = itemId;
    if (quantity > 1) {
        for (const auto& variant : item.stackVariants) {
            if (variant.itemId && variant.amount > 0 && quantity >= variant.amount) {
                visualId = *variant.itemId;
            }
        }
    }
    return visualId;
}

eld::graphics::RgbaImage ItemIconRenderer::render(std::uint16_t visualId) const {
    const auto itemOwner = items_.read(visualId);
    const auto& item = *itemOwner;
    const auto modelItem = item.noteTemplateId ? items_.read(*item.noteTemplateId) : itemOwner;
    auto image = renderModel(*modelItem, 1.0f);
    drawOutline(image);
    drawShadow(image);
    if (!image.pixels.empty() && item.noteTemplateId && item.noteItemId) {
        const auto baseOwner = items_.read(visualItem(*item.noteItemId, 10));
        const auto& base = *baseOwner;
        auto overlay = renderModel(base, 1.5f);
        drawOutline(overlay);
        for (std::size_t index = 0; index < overlay.pixels.size(); ++index) {
            if (overlay.pixels[index].alpha != 0) {
                image.pixels[index] = overlay.pixels[index];
            }
        }
    }
    return image;
}

eld::graphics::RgbaImage ItemIconRenderer::renderModel(
    const eld::item::ItemDefinition& item, float zoomScale) const {
    const auto source = eld::graphics::ItemAppearanceBuilder{}.buildInventory(item, models_);
    if (!source || source->vertices.empty()) {
        return {};
    }
    float modelHeight = 0.0f;
    for (const auto& vertex : source->vertices) {
        modelHeight = std::max(modelHeight, -vertex.y);
    }

    auto model = *eld::graphics::ModelBuilder(textures_).build(*source);
    const float pitch = item.rotationX * AngleScale;
    const float yaw = item.rotationY * AngleScale;
    const float roll = item.rotationZ * AngleScale;
    const float sinPitch = std::sin(pitch);
    const float cosPitch = std::cos(pitch);
    const float sinYaw = std::sin(yaw);
    const float cosYaw = std::cos(yaw);
    const float sinRoll = std::sin(roll);
    const float cosRoll = std::cos(roll);

    const float zoom = item.zoom * zoomScale;
    const float offsetY = zoom * sinPitch + modelHeight * 0.5f + item.offsetY;
    const float offsetZ = zoom * cosPitch + item.offsetY;
    const auto light = eld::math::Vec3{-50, 10, -50}.normalized();
    const float ambient = 64.0f + item.ambient;
    const float directionalScale = 65536.0f / (768.0f + item.contrast);
    for (auto& mesh : model.meshes) {
        for (auto& vertex : mesh.vertices) {
            // The inventory pose uses native model Y down and positive view depth.
            const float nativeY = -vertex.position.y;
            const float rollX = vertex.position.x * cosRoll + nativeY * sinRoll;
            const float rollY = nativeY * cosRoll - vertex.position.x * sinRoll;
            const float x = rollX * cosYaw + vertex.position.z * sinYaw + item.offsetX;
            const float y = rollY + offsetY;
            const float z = vertex.position.z * cosYaw - rollX * sinYaw + offsetZ;
            vertex.position = {x, z * sinPitch - y * cosPitch, y * sinPitch + z * cosPitch};

            lightIcon(vertex.color, ambient + vertex.normal.dot(light) * directionalScale);
        }
    }

    eld::render::RenderScene scene;
    scene.camera.viewportWidth = IconSize;
    scene.camera.viewportHeight = IconSize;
    scene.camera.verticalFov = 2.0f * std::atan(IconSize / 1024.0f);
    scene.objects.push_back({.model = eld::render::RenderModel::create(std::move(model))});

    const auto frame = eld::render::SoftwareRenderer{}.render(scene, {0, 0, 0, 0});
    eld::graphics::RgbaImage image{IconSize, IconSize, {}};
    image.pixels.reserve(IconSize * IconSize);
    for (std::size_t index = 0; index < IconSize * IconSize; ++index) {
        const auto& pixel = frame.color().data()[index];
        image.pixels.push_back({pixel.red, pixel.green, pixel.blue, pixel.alpha});
    }
    return image;
}

} // namespace eld::client
