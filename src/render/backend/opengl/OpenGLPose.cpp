#include "OpenGLRenderer.h"

#include <cstddef>
#include <cstring>
#include <limits>
#include <stdexcept>

#include "render/scene/Pose.h"

namespace eld::render::opengl {
namespace {

constexpr GLuint PaletteBinding = 0;

constexpr std::string_view VertexPose = R"GLSL(
layout(location = 4) in uvec4 aJoints;
layout(location = 5) in vec4 aWeights;
layout(std140) uniform PosePalette {
    mat4 uJoints[PALETTE_LIMIT];
};
uniform int uPoseMode;
uniform mat4 uRigid;

mat4 modelPose() {
    if (uPoseMode == 1) {
        return uRigid;
    }
    float total = aWeights.x + aWeights.y + aWeights.z + aWeights.w;
    if (total == 0.0) {
        return uRigid;
    }
    mat4 matrix = mat4(0.0);
    for (int i = 0; i < 4; ++i) {
        if (aWeights[i] > 0.0) {
            matrix += aWeights[i] * uJoints[aJoints[i]];
        }
    }
    return matrix / total;
}

vec3 poseNormal(mat4 matrix, vec3 normal) {
    vec3 x = matrix[0].xyz;
    vec3 y = matrix[1].xyz;
    vec3 z = matrix[2].xyz;
    vec3 a = cross(y, z);
    float det = dot(x, a);
    vec3 value = a * normal.x + cross(z, x) * normal.y + cross(x, y) * normal.z;
    float magnitude = length(value);
    if (magnitude > 0.0 && !isinf(magnitude) && det != 0.0 && !isinf(det) && !isnan(det)) {
        return value * (sign(det) / magnitude);
    }
    return normal;
}

vec3 posePosition(vec3 position) {
    return uPoseMode == 0 ? position : (modelPose() * vec4(position, 1.0)).xyz;
}
)GLSL";

}

std::string OpenGLRenderer::poseVertexSource(std::string_view body) const {
    std::string source = "#version 330 core\n#define PALETTE_LIMIT " + std::to_string(paletteLimit_) + "\n";
    source += VertexPose;
    source += body;
    return source;
}

OpenGLRenderer::PoseUniforms OpenGLRenderer::poseUniforms(GLuint program) {
    const auto block = glGetUniformBlockIndex(program, "PosePalette");
    const PoseUniforms uniforms{
        glGetUniformLocation(program, "uPoseMode"),
        glGetUniformLocation(program, "uRigid")
    };
    if (block == GL_INVALID_INDEX || uniforms.mode < 0 || uniforms.rigid < 0) {
        throw std::runtime_error("OpenGL shader is missing pose inputs");
    }
    glUniformBlockBinding(program, block, PaletteBinding);
    return uniforms;
}

void OpenGLRenderer::uploadPosePalettes(const RenderScene& scene) {
    using eld::math::Mat4;
    const auto blockBytes = paletteLimit_ * sizeof(Mat4);
    constexpr auto MaximumBuffer = static_cast<std::size_t>(std::numeric_limits<GLsizeiptr>::max());
    std::size_t size = 0;
    std::size_t end = 0;
    for (const auto& object : scene.objects) {
        if (!object.visible || !object.pose) {
            continue;
        }
        for (const auto& mesh : object.pose->meshes()) {
            if (mesh.palette.empty() || paletteOffsets_.contains(&mesh)) {
                continue;
            }
            // Every binding exposes a full declared block. Only its live matrices
            // are indexed, so adjacent palettes may share unused block space.
            const auto padding = (paletteAlignment_ - end % paletteAlignment_) % paletteAlignment_;
            if (end > MaximumBuffer - padding - blockBytes) {
                throw std::length_error("OpenGL pose palettes exceed the streaming buffer range");
            }
            const auto offset = end + padding;
            paletteOffsets_.emplace(&mesh, static_cast<GLintptr>(offset));
            size = offset + blockBytes;
            end = offset + mesh.palette.size() * sizeof(Mat4);
        }
    }
    if (size == 0) {
        return;
    }
    if (!paletteBuffer_) {
        glGenBuffers(1, &paletteBuffer_);
    }
    glBindBuffer(GL_UNIFORM_BUFFER, paletteBuffer_);
    glBufferData(GL_UNIFORM_BUFFER, static_cast<GLsizeiptr>(size), nullptr, GL_STREAM_DRAW);
    auto* destination = static_cast<std::byte*>(glMapBufferRange(GL_UNIFORM_BUFFER, 0,
        static_cast<GLsizeiptr>(end), GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT));
    if (!destination) {
        throw std::runtime_error("Could not map the OpenGL pose streaming buffer");
    }
    for (const auto& [mesh, offset] : paletteOffsets_) {
        const auto bytes = mesh->palette.size() * sizeof(Mat4);
        std::memcpy(destination + offset, mesh->palette.data(), bytes);
        stats_.poseUploadBytes += bytes;
    }
    if (glUnmapBuffer(GL_UNIFORM_BUFFER) != GL_TRUE) {
        throw std::runtime_error("OpenGL pose streaming buffer upload failed");
    }
}

void OpenGLRenderer::bindPose(const PoseUniforms& uniforms, const Pose* pose, std::size_t meshIndex) {
    const auto* mesh = pose ? &pose->meshes()[meshIndex] : nullptr;
    const GLint mode = !mesh ? 0 : mesh->palette.empty() ? 1 : 2;
    if (mode != currentPoseMode_) {
        glUniform1i(uniforms.mode, mode);
        currentPoseMode_ = mode;
    }
    if (!mesh) {
        return;
    }
    glUniformMatrix4fv(uniforms.rigid, 1, GL_FALSE, &mesh->rigid.m[0][0]);
    stats_.poseUploadBytes += sizeof(eld::math::Mat4);
    if (mode != 2) {
        return;
    }
    glBindBufferRange(GL_UNIFORM_BUFFER, PaletteBinding, paletteBuffer_, paletteOffsets_.at(mesh),
                      static_cast<GLsizeiptr>(paletteLimit_ * sizeof(eld::math::Mat4)));
}

}
