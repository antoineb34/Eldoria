#include "OpenGLRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>

namespace eld::render::opengl {

namespace {

constexpr GLsizei ShadowSize = 1024;
constexpr float ShadowRadius = 34.0f;
constexpr float ShadowDepth = 72.0f;

constexpr const char* ShadowVertexSource = R"GLSL(
#version 330 core

layout(location = 0) in vec3 aPosition;
uniform mat4 uShadowMvp;

void main() {
    gl_Position = uShadowMvp * vec4(aPosition, 1.0);
}
)GLSL";

constexpr const char* ShadowFragmentSource = R"GLSL(
#version 330 core

void main() {}
)GLSL";

}

void OpenGLRenderer::prepareShadowMesh(
    GpuMesh& gpuMesh, const RenderMesh& mesh, const ModelResource& model
) {
    for (const auto& section : mesh.sections) {
        const auto& material = model.materials[section.materialIndex];
        if (section.indexCount == 0 || material.unlit || material.alphaMode != AlphaMode::Opaque) {
            continue;
        }

        auto& ranges = gpuMesh.shadowRanges;
        if (!ranges.empty() && ranges.back().firstIndex + ranges.back().indexCount == section.firstIndex) {
            ranges.back().indexCount += section.indexCount;
        } else {
            ranges.push_back({section.firstIndex, section.indexCount});
        }
    }
    if (mesh.sections.empty() && gpuMesh.indexCount > 0) {
        gpuMesh.shadowRanges.push_back({0, static_cast<std::uint32_t>(gpuMesh.indexCount)});
    }
    if (gpuMesh.shadowRanges.empty()) {
        return;
    }

    auto minimum = mesh.vertices.front().position;
    auto maximum = minimum;
    for (const auto& vertex : mesh.vertices) {
        const auto& position = vertex.position;
        minimum = {std::min(minimum.x, position.x), std::min(minimum.y, position.y),
                   std::min(minimum.z, position.z)};
        maximum = {std::max(maximum.x, position.x), std::max(maximum.y, position.y),
                   std::max(maximum.z, position.z)};
    }
    gpuMesh.shadowCenter = (minimum + maximum) * 0.5f;
    gpuMesh.shadowRadius = (maximum - minimum).length() * 0.5f;
}

void OpenGLRenderer::initializeShadowMap() {
    shadowProgram_ = createProgram(ShadowVertexSource, ShadowFragmentSource);
    shadowMvpLocation_ = glGetUniformLocation(shadowProgram_, "uShadowMvp");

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
    if (!complete || shadowMvpLocation_ < 0) {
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

void OpenGLRenderer::renderShadowMap(const RenderScene& scene) {
    if (!shadowFramebuffer_) {
        initializeShadowMap();
    }

    // Fit a bounded orthographic light view around the current camera's scene area.
    // Snap the light-space center to whole shadow texels as the camera moves.
    const auto right = eld::math::Vec3{0.0f, 1.0f, 0.0f}.cross(SunDirection).normalized();
    const auto up = SunDirection.cross(right);
    const auto& cameraPosition = scene.camera.position;
    constexpr float texel = 2.0f * ShadowRadius / ShadowSize;
    const float centerX = std::round(cameraPosition.dot(right) / texel) * texel;
    const float centerY = std::round(cameraPosition.dot(up) / texel) * texel;
    const float centerZ = cameraPosition.dot(SunDirection);
    shadowViewProjection_ = {{
        {right.x / ShadowRadius, up.x / ShadowRadius, -SunDirection.x / ShadowDepth, 0.0f},
        {right.y / ShadowRadius, up.y / ShadowRadius, -SunDirection.y / ShadowDepth, 0.0f},
        {right.z / ShadowRadius, up.z / ShadowRadius, -SunDirection.z / ShadowDepth, 0.0f},
        {-centerX / ShadowRadius, -centerY / ShadowRadius, centerZ / ShadowDepth, 1.0f}
    }};

    GLint drawFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, shadowFramebuffer_);
    glViewport(0, 0, ShadowSize, ShadowSize);
    glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);
    glUseProgram(shadowProgram_);

    const auto restore = [drawFramebuffer] {
        glBindVertexArray(0);
        glUseProgram(0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, drawFramebuffer);
    };
    try {
        for (const auto& object : scene.objects) {
            if (!object.visible) {
                continue;
            }
            const auto* model = models_.find(object.model);
            if (!model) {
                continue;
            }

            const auto& gpuModel = ensureModel(object.model, *model);
            const auto matrix = buildModelMatrix(object.transform);
            const auto mvp = matrix * shadowViewProjection_;
            const auto& scale = object.transform.scale;
            const float maxScale = std::max({std::abs(scale.x), std::abs(scale.y), std::abs(scale.z)});
            bool modelMatrixSet = false;

            for (const auto& mesh : gpuModel.meshes) {
                if (mesh.shadowRanges.empty()) {
                    continue;
                }
                const auto center = matrix.transformPoint(mesh.shadowCenter);
                const float radius = mesh.shadowRadius * maxScale;
                if (std::abs(center.dot(right) - centerX) > ShadowRadius + radius ||
                    std::abs(center.dot(up) - centerY) > ShadowRadius + radius ||
                    std::abs(center.dot(SunDirection) - centerZ) > ShadowDepth + radius) {
                    continue;
                }
                if (!modelMatrixSet) {
                    glUniformMatrix4fv(shadowMvpLocation_, 1, GL_FALSE, &mvp.m[0][0]);
                    modelMatrixSet = true;
                }
                glBindVertexArray(mesh.vao);
                for (const auto& range : mesh.shadowRanges) {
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
