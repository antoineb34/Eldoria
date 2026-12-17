#include "OpenGLRenderer.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <cstdint>
#include <stdexcept>

#include "render/scene/Pose.h"

namespace eld::render::opengl {

namespace {

constexpr GLsizei ShadowSize = 1024;
constexpr float ShadowRadius = 34.0f;
constexpr float ShadowDepth = 72.0f;

bool outsideLightVolume(const ModelBounds& bounds, const eld::math::Mat4& lightTransform) {
    const auto halfSize = (bounds.maximum - bounds.minimum) * 0.5f;
    const auto center = lightTransform.transformPoint(bounds.minimum + halfSize);

    // The shadow projection is orthographic. Project the box's half extents
    // onto each light axis and compare its interval to the clip cube.
    const auto outsideAxis = [&](std::size_t axis, float coordinate) {
        const auto& matrix = lightTransform.m;
        const float radius = std::abs(matrix[0][axis]) * halfSize.x +
            std::abs(matrix[1][axis]) * halfSize.y + std::abs(matrix[2][axis]) * halfSize.z;
        const float magnitude = std::abs(coordinate);
        const float margin = 0.002f + 16.0f * std::numeric_limits<float>::epsilon() * (magnitude + radius);
        return std::isfinite(magnitude) && std::isfinite(radius) && magnitude - radius > 1.0f + margin;
    };
    return outsideAxis(0, center.x) || outsideAxis(1, center.y) || outsideAxis(2, center.z);
}

constexpr const char* ShadowVertexSource = R"GLSL(
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec4 aColor;
layout(location = 3) in vec2 aUv;
uniform mat4 uShadowMvp;

out vec2 vUv;
out float vAlpha;

void main() {
    gl_Position = uShadowMvp * vec4(posePosition(aPosition), 1.0);
    vUv = aUv;
    vAlpha = aColor.a;
}
)GLSL";

constexpr const char* ShadowFragmentSource = R"GLSL(
#version 330 core

in vec2 vUv;
in float vAlpha;

uniform bool uMasked;
uniform bool uHasTexture;
uniform sampler2D uTexture;

void main() {
    if (uMasked) {
        float alpha = vAlpha;
        if (uHasTexture) {
            alpha *= texture(uTexture, vUv).a;
        }
        if (alpha < 0.5) {
            discard;
        }
    }
}
)GLSL";

}

void OpenGLRenderer::prepareShadowMesh(
    GpuMesh& gpuMesh, const RenderMesh& mesh, const RenderModel& model
) {
    for (const auto& section : mesh.sections) {
        const auto& material = model.materials[section.materialIndex];
        if (section.indexCount == 0 || material.unlit || material.alphaMode == AlphaMode::Blended) {
            continue;
        }

        // A textured cache face can be masked even when every texel is solid.
        const auto maskMaterial = material.alphaMode == AlphaMode::Masked
            ? std::optional{section.materialIndex} : std::nullopt;
        auto& ranges = gpuMesh.shadowRanges;
        if (!ranges.empty() && ranges.back().maskMaterial == maskMaterial &&
            ranges.back().firstIndex + ranges.back().indexCount == section.firstIndex) {
            ranges.back().indexCount += section.indexCount;
        } else {
            ranges.push_back({section.firstIndex, section.indexCount, maskMaterial});
        }
    }
    if (mesh.sections.empty() && gpuMesh.indexCount > 0) {
        gpuMesh.shadowRanges.push_back({0, static_cast<std::uint32_t>(gpuMesh.indexCount), std::nullopt});
    }
    // A single mesh already has its bounds on the CPU model.
    if (gpuMesh.shadowRanges.empty() || model.meshes.size() == 1) {
        return;
    }

    gpuMesh.shadowBounds = mesh.bounds;
}

void OpenGLRenderer::initializeShadowMap() {
    const auto vertexSource = poseVertexSource(ShadowVertexSource);
    shadowProgram_ = createProgram(vertexSource.c_str(), ShadowFragmentSource);
    try {
        shadowPose_ = poseUniforms(shadowProgram_);
    } catch (...) {
        destroyShadowMap();
        throw;
    }
    shadowMvpLocation_ = glGetUniformLocation(shadowProgram_, "uShadowMvp");
    casterMaskedLocation_ = glGetUniformLocation(shadowProgram_, "uMasked");
    casterHasTextureLocation_ = glGetUniformLocation(shadowProgram_, "uHasTexture");
    casterTextureLocation_ = glGetUniformLocation(shadowProgram_, "uTexture");

    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);

    glActiveTexture(GL_TEXTURE1);
    glGenTextures(1, &shadowTexture_);
    glBindTexture(GL_TEXTURE_2D, shadowTexture_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, ShadowSize, ShadowSize,
                 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);

    glGenFramebuffers(1, &shadowFramebuffer_);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFramebuffer_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadowTexture_, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, drawFramebuffer);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, readFramebuffer);
    if (!complete || shadowMvpLocation_ < 0 || casterMaskedLocation_ < 0 ||
        casterHasTextureLocation_ < 0 || casterTextureLocation_ < 0) {
        destroyShadowMap();
        throw std::runtime_error("Could not initialize the Enhanced Classic shadow map");
    }
}

void OpenGLRenderer::destroyShadowMap() {
    if (shadowFramebuffer_) {
        glDeleteFramebuffers(1, &shadowFramebuffer_);
    }
    if (shadowTexture_) {
        glDeleteTextures(1, &shadowTexture_);
    }
    if (shadowProgram_) {
        glDeleteProgram(shadowProgram_);
    }
    shadowFramebuffer_ = 0;
    shadowTexture_ = 0;
    shadowProgram_ = 0;
}

std::size_t OpenGLRenderer::shadowMapBytes() const {
    return shadowTexture_ ? static_cast<std::size_t>(ShadowSize) * ShadowSize * 3 : 0;
}

void OpenGLRenderer::renderShadowMap(const RenderScene& scene, const eld::math::Vec3& sunlightDirection) {
    if (!shadowFramebuffer_) {
        initializeShadowMap();
    }

    // Fit a bounded orthographic light view around the current camera's scene area.
    // Snap the light-space center to whole shadow texels as the camera moves.
    const auto referenceUp = sunlightDirection.x == 0.0f && sunlightDirection.z == 0.0f
        ? eld::math::Vec3{0.0f, 0.0f, 1.0f} : eld::math::Vec3{0.0f, 1.0f, 0.0f};
    const auto right = referenceUp.cross(sunlightDirection).normalized();
    const auto up = sunlightDirection.cross(right);
    const auto& cameraPosition = scene.camera.position;
    constexpr float texel = 2.0f * ShadowRadius / ShadowSize;
    const float centerX = std::round(cameraPosition.dot(right) / texel) * texel;
    const float centerY = std::round(cameraPosition.dot(up) / texel) * texel;
    const float centerZ = cameraPosition.dot(sunlightDirection);
    shadowViewProjection_ = {{
        {right.x / ShadowRadius, up.x / ShadowRadius, -sunlightDirection.x / ShadowDepth, 0.0f},
        {right.y / ShadowRadius, up.y / ShadowRadius, -sunlightDirection.y / ShadowDepth, 0.0f},
        {right.z / ShadowRadius, up.z / ShadowRadius, -sunlightDirection.z / ShadowDepth, 0.0f},
        {-centerX / ShadowRadius, -centerY / ShadowRadius, centerZ / ShadowDepth, 1.0f}
    }};

    GLint drawFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, shadowFramebuffer_);
    // Classic walls can be single-sided and face away from the sun.
    const bool restoreFaceCulling = glIsEnabled(GL_CULL_FACE) == GL_TRUE;
    glDisable(GL_CULL_FACE);
    glViewport(0, 0, ShadowSize, ShadowSize);
    glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);
    glUseProgram(shadowProgram_);
    currentPoseMode_ = 0;
    glUniform1i(shadowPose_.mode, 0);
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(casterTextureLocation_, 0);

    const auto restore = [drawFramebuffer, restoreFaceCulling] {
        glBindTexture(GL_TEXTURE_2D, 0);
        glBindVertexArray(0);
        glUseProgram(0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, drawFramebuffer);
        if (restoreFaceCulling) {
            glEnable(GL_CULL_FACE);
        }
    };
    try {
        for (const auto& object : scene.objects) {
            if (!object.visible || object.overlay) {
                continue;
            }
            const auto& model = object.model;
            if (!model) {
                continue;
            }

            const auto matrix = buildModelMatrix(object.transform);
            const auto mvp = matrix * shadowViewProjection_;
            const auto& bounds = object.pose ? object.pose->bounds() : model->bounds;
            if (bounds && outsideLightVolume(*bounds, mvp)) {
                continue;
            }

            const auto& gpuModel = ensureModel(model);
            bool modelMatrixSet = false;

            for (std::size_t index = 0; index < gpuModel.meshes.size(); ++index) {
                const auto& mesh = gpuModel.meshes[index];
                if (mesh.shadowRanges.empty() ||
                    (!object.pose && mesh.shadowBounds && outsideLightVolume(*mesh.shadowBounds, mvp))) {
                    continue;
                }
                if (!modelMatrixSet) {
                    glUniformMatrix4fv(shadowMvpLocation_, 1, GL_FALSE, &mvp.m[0][0]);
                    modelMatrixSet = true;
                }
                bindPose(shadowPose_, object.pose.get(), index);
                glBindVertexArray(mesh.vao);
                for (const auto& range : mesh.shadowRanges) {
                    glUniform1i(casterMaskedLocation_, range.maskMaterial.has_value());
                    if (range.maskMaterial) {
                        const auto& material = model->materials[*range.maskMaterial];
                        const bool hasTexture = static_cast<bool>(material.texture);
                        glUniform1i(casterHasTextureLocation_, hasTexture);
                        if (hasTexture) {
                            auto& texture = ensureTexture(material.texture);
                            glBindTexture(GL_TEXTURE_2D, texture.id);
                            if (material.sampler.mipmap != MipmapFilter::None) {
                                ensureMipmaps(texture);
                            }
                            configureTextureSampler(material.sampler, false);
                        }
                    }
                    const auto byteOffset = static_cast<std::uintptr_t>(range.firstIndex) * sizeof(std::uint32_t);
                    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(range.indexCount),
                                   GL_UNSIGNED_INT, reinterpret_cast<const void*>(byteOffset));
                    ++stats_.shadowDrawCalls;
                    stats_.shadowTriangles += range.indexCount / 3;
                }
            }
        }
    } catch (...) {
        restore();
        throw;
    }
    restore();
    stats_.shadowMapBytes = shadowMapBytes();
}

}
