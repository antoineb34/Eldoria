#include "ScenePicker.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "SceneRay.h"

namespace eld::graphics {
namespace {

using eld::math::Mat4;
using eld::math::Vec3;
using namespace eld::render;

Mat4 inverseModelMatrix(const Transform& transform) {
    return Mat4::translation(transform.position * -1.0f)
        * Mat4::rotationZ(-transform.rotation.z)
        * Mat4::rotationY(-transform.rotation.y)
        * Mat4::rotationX(-transform.rotation.x)
        * Mat4::scale({1.0f / transform.scale.x, 1.0f / transform.scale.y, 1.0f / transform.scale.z});
}

SceneRay transformRay(const SceneRay& ray, const Mat4& matrix) {
    const auto direction = matrix.transform({ray.direction.x, ray.direction.y, ray.direction.z, 0.0f});
    return {matrix.transformPoint(ray.origin), {direction.x, direction.y, direction.z}};
}

bool intersectsBounds(const SceneRay& ray, const ModelBounds& bounds, float first, float last) {
    const auto overlapsAxis = [&first, &last](float origin, float direction, float min, float max) {
        // Expand the slab by a small relative tolerance for a ray on a mesh edge.
        const float margin = 0.000001f * std::max({1.0f, std::abs(min), std::abs(max)});
        min -= margin;
        max += margin;
        if (direction == 0.0f) {
            return origin >= min && origin <= max;
        }
        const float near = (min - origin) / direction;
        const float far = (max - origin) / direction;
        first = std::max(first, std::min(near, far));
        last = std::min(last, std::max(near, far));
        return first <= last;
    };
    return overlapsAxis(ray.origin.x, ray.direction.x, bounds.minimum.x, bounds.maximum.x)
        && overlapsAxis(ray.origin.y, ray.direction.y, bounds.minimum.y, bounds.maximum.y)
        && overlapsAxis(ray.origin.z, ray.direction.z, bounds.minimum.z, bounds.maximum.z);
}

float address(float coordinate, TextureAddressMode mode) {
    return mode == TextureAddressMode::Clamp
        ? std::clamp(coordinate, 0.0f, 1.0f)
        : coordinate - std::floor(coordinate);
}

float textureAlpha(const TextureResource& texture, const TextureSampler& sampler, float u, float v) {
    const auto alphaAt = [&texture, &sampler](int x, int y) {
        const auto texel = [](int index, int size, TextureAddressMode mode) {
            if (mode == TextureAddressMode::Clamp) {
                return std::clamp(index, 0, size - 1);
            }
            return (index + size) % size;
        };
        const auto index = std::size_t(texel(y, texture.height, sampler.addressV)) * texture.width
            + texel(x, texture.width, sampler.addressU);
        return texture.rgba[index * 4 + 3] / 255.0f;
    };

    const float x = address(u, sampler.addressU) * texture.width;
    const float y = address(v, sampler.addressV) * texture.height;
    if (sampler.filter == TextureFilter::Nearest) {
        return alphaAt(static_cast<int>(x), static_cast<int>(y));
    }

    // OpenGL's normalized linear lookup centers filtering on texel centers.
    const auto left = static_cast<int>(std::floor(x - 0.5f));
    const auto bottom = static_cast<int>(std::floor(y - 0.5f));
    const float s = x - 0.5f - left;
    const float t = y - 0.5f - bottom;
    return std::lerp(std::lerp(alphaAt(left, bottom), alphaAt(left + 1, bottom), s),
                     std::lerp(alphaAt(left, bottom + 1), alphaAt(left + 1, bottom + 1), s), t);
}

bool visibleAt(
    const RenderMaterial* material, const TextureResource* texture,
    const RenderVertex& a, const RenderVertex& b, const RenderVertex& c, const TriangleIntersection& hit
) {
    if (!material || material->alphaMode == AlphaMode::Opaque) {
        return true;
    }

    const float weightA = 1.0f - hit.u - hit.v;
    float alpha = weightA * a.color.w + hit.u * b.color.w + hit.v * c.color.w;
    if (texture) {
        const float s = weightA * a.uv.x + hit.u * b.uv.x + hit.v * c.uv.x;
        const float t = weightA * a.uv.y + hit.u * b.uv.y + hit.v * c.uv.y;
        if (!std::isfinite(s) || !std::isfinite(t)) {
            return false;
        }
        alpha *= textureAlpha(*texture, material->sampler, s, t);
    }
    return material->alphaMode == AlphaMode::Masked ? alpha >= 0.5f : alpha > 0.0f;
}

}

std::optional<ScenePickHit> ScenePicker::pick(
    const RenderScene& scene, const ModelManager& models, const TextureManager& textures,
    float viewportX, float viewportY
) const {
    const auto ray = makeSceneRay(scene.camera, viewportX, viewportY);
    if (!ray) {
        return std::nullopt;
    }

    std::optional<ScenePickHit> picked;
    float nearest = scene.camera.farPlane;
    for (std::size_t objectIndex = 0; objectIndex < scene.objects.size(); ++objectIndex) {
        const auto& object = scene.objects[objectIndex];
        if (!object.visible) {
            continue;
        }
        const auto* model = models.find(object.model);
        if (!model) {
            continue;
        }

        const auto& scale = object.transform.scale;
        const bool invertible = scale.x != 0.0f && scale.y != 0.0f && scale.z != 0.0f;
        const SceneRay localRay = invertible ? transformRay(*ray, inverseModelMatrix(object.transform)) : *ray;
        if (invertible && model->bounds && !intersectsBounds(localRay, *model->bounds, scene.camera.nearPlane, nearest)) {
            continue;
        }
        const auto modelMatrix = invertible ? Mat4::identity() : buildModelMatrix(object.transform);
        const auto position = [&](const RenderVertex& vertex) {
            return invertible ? vertex.position : modelMatrix.transformPoint(vertex.position);
        };

        for (std::size_t meshIndex = 0; meshIndex < model->meshes.size(); ++meshIndex) {
            const auto& mesh = model->meshes[meshIndex];
            const auto pickIndices = [&](std::size_t first, std::size_t count, const RenderMaterial* material) {
                const auto* texture = material && material->alphaMode != AlphaMode::Opaque && material->texture
                    ? textures.find(*material->texture) : nullptr;
                for (std::size_t i = first; i < first + count; i += 3) {
                    const auto& a = mesh.vertices[mesh.indices[i]];
                    const auto& b = mesh.vertices[mesh.indices[i + 1]];
                    const auto& c = mesh.vertices[mesh.indices[i + 2]];
                    const auto hit = intersectTriangle(localRay, position(a), position(b), position(c));
                    // LitWorld uses GL_LESS and writes depth for all visible fragments.
                    if (hit && hit->depth >= scene.camera.nearPlane && hit->depth < nearest &&
                        visibleAt(material, texture, a, b, c, *hit)) {
                        picked = ScenePickHit{objectIndex, meshIndex, i, hit->depth};
                        nearest = hit->depth;
                    }
                }
            };
            if (mesh.sections.empty()) {
                pickIndices(0, mesh.indices.size(), nullptr);
            } else {
                for (const auto& section : mesh.sections) {
                    pickIndices(section.firstIndex, section.indexCount, &model->materials[section.materialIndex]);
                }
            }
        }
    }
    return picked;
}

}
