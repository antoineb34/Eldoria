#include "ScenePicker.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "SceneRay.h"
#include "render/scene/Pose.h"

namespace eld::render {
namespace {

using eld::math::Mat4;
using eld::math::Vec3;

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


float address(float coordinate, TextureAddressMode mode) {
    return mode == TextureAddressMode::Clamp
        ? std::clamp(coordinate, 0.0f, 1.0f)
        : coordinate - std::floor(coordinate);
}

float textureAlpha(const Texture& texture, const Sampler& sampler, float u, float v) {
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
    const RenderMaterial* material,
    const RenderVertex& a, const RenderVertex& b, const RenderVertex& c, const TriangleIntersection& hit
) {
    if (!material || material->alphaMode == AlphaMode::Opaque) {
        return true;
    }

    const float weightA = 1.0f - hit.u - hit.v;
    float alpha = weightA * a.color.w + hit.u * b.color.w + hit.v * c.color.w;
    if (material->texture) {
        const float s = weightA * a.uv.x + hit.u * b.uv.x + hit.v * c.uv.x;
        const float t = weightA * a.uv.y + hit.u * b.uv.y + hit.v * c.uv.y;
        if (!std::isfinite(s) || !std::isfinite(t)) {
            return false;
        }
        alpha *= textureAlpha(*material->texture, material->sampler, s, t);
    }
    return material->alphaMode == AlphaMode::Masked ? alpha >= 0.5f : alpha > 0.0f;
}

}

std::optional<ScenePickHit> ScenePicker::pick(
    const RenderScene& scene,
    float viewportX, float viewportY, PickingProjection projection
) const {
    const auto ray =
        projection == PickingProjection::ModelPreview
            ? makePreviewSceneRay(
                scene.camera, viewportX, viewportY)
            : makeSceneRay(
                scene.camera, viewportX, viewportY);
    if (!ray) {
        return std::nullopt;
    }

    std::optional<ScenePickHit> picked;
    float nearest = scene.camera.farPlane;
    for (std::size_t objectIndex = 0; objectIndex < scene.objects.size(); ++objectIndex) {
        const auto& object = scene.objects[objectIndex];
        if (!object.visible || object.overlay) {
            continue;
        }
        const auto& model = object.model;
        if (!model) {
            continue;
        }

        if (object.pose) {
            object.pose->requireModel(model);
        }
        const auto& bounds = object.pose ? object.pose->bounds() : model->bounds;
        const auto& scale = object.transform.scale;
        const bool invertible = scale.x != 0.0f && scale.y != 0.0f && scale.z != 0.0f;
        const SceneRay localRay = invertible ? transformRay(*ray, inverseModelMatrix(object.transform)) : *ray;
        if (invertible && bounds && !intersectsBounds(localRay, *bounds, scene.camera.nearPlane, nearest)) {
            continue;
        }
        const auto modelMatrix = invertible ? Mat4::identity() : buildModelMatrix(object.transform);
        const auto position = [&](const RenderVertex& vertex) {
            return invertible ? vertex.position : modelMatrix.transformPoint(vertex.position);
        };

        for (std::size_t meshIndex = 0; meshIndex < model->meshes.size(); ++meshIndex) {
            const auto& mesh = model->meshes[meshIndex];
            const auto posed = object.pose ? deformVertices(mesh, object.pose->meshes()[meshIndex]) : std::vector<RenderVertex>{};
            const auto& vertices = object.pose ? posed : mesh.vertices;
            const auto pickIndices = [&](std::size_t first, std::size_t count, const RenderMaterial* material) {
                for (std::size_t i = first; i < first + count; i += 3) {
                    const auto& a = vertices[mesh.indices[i]];
                    const auto& b = vertices[mesh.indices[i + 1]];
                    const auto& c = vertices[mesh.indices[i + 2]];
                    const auto hit = intersectTriangle(localRay, position(a), position(b), position(c));
                    // LitWorld uses GL_LESS and writes depth for all visible fragments.
                    if (hit && hit->depth >= scene.camera.nearPlane && hit->depth < nearest &&
                        visibleAt(material, a, b, c, *hit)) {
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
