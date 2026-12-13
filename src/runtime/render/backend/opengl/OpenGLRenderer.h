#pragma once

#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <glad/gl.h>

#include "render/camera/Camera.h"
#include "render/model/ModelHandle.h"
#include "render/model/ModelManager.h"
#include "render/model/ModelResource.h"
#include "render/scene/RenderScene.h"
#include "render/scene/Transform.h"
#include "render/texture/TextureManager.h"

namespace eld::render::opengl {

class OpenGLRenderer {
public:
    enum class PolygonMode {
        Fill,
        Wireframe
    };

    struct FrameStats {
        std::uint64_t objects = 0;
        std::uint64_t meshes = 0;
        std::uint64_t sectionsDrawn = 0;

        std::uint64_t drawCalls = 0;
        std::uint64_t triangles = 0;

        std::uint64_t uniqueModels = 0;
        std::uint64_t uniqueTextures = 0;

        std::uint64_t drawTextureBinds = 0;
        std::uint64_t samplerConfigurations = 0;

        std::uint64_t modelUploads = 0;
        std::uint64_t textureUploads = 0;
    };

    // The managers and the current OpenGL context must outlive the renderer.
    OpenGLRenderer(
        const ModelManager& models,
        const TextureManager& textures
    );

    ~OpenGLRenderer();

    OpenGLRenderer(
        const OpenGLRenderer&
    ) = delete;

    OpenGLRenderer& operator=(
        const OpenGLRenderer&
    ) = delete;

    // Draws into the bound framebuffer in the same context used at construction.
    FrameStats render(
        const RenderScene& scene,
        PolygonMode polygonMode = PolygonMode::Fill
    );

private:
    void beginFrame(
        const Camera& camera,
        PolygonMode polygonMode
    );

    void drawModel(
        ModelHandle handle,
        const ModelResource& model,
        const Transform& transform
    );

    void endFrame();

    struct GpuMesh {
        GLuint vao = 0;
        GLuint vbo = 0;
        GLuint ebo = 0;

        GLsizei indexCount = 0;
    };

    struct GpuModel {
        std::vector<GpuMesh> meshes;
    };

    const GpuModel& ensureModel(
        ModelHandle handle,
        const ModelResource& model
    );

    GLuint ensureTexture(
        TextureHandle handle
    );

    void destroyGpuModel(
        GpuModel& model
    );

    static std::uint64_t modelKey(
        ModelHandle handle
    );

    static std::uint64_t textureKey(
        TextureHandle handle
    );

    const ModelManager& models_;
    const TextureManager& textures_;

    std::unordered_map<
        std::uint64_t,
        GpuModel
    > modelCache_;

    std::unordered_map<
        std::uint64_t,
        GLuint
    > textureCache_;

    GLuint program_ = 0;

    GLint modelLocation_ = -1;
    GLint viewLocation_ = -1;
    GLint projectionLocation_ = -1;

    GLint textureLocation_ = -1;
    GLint hasTextureLocation_ = -1;
    GLint alphaModeLocation_ = -1;
    GLint unlitLocation_ = -1;

    FrameStats stats_{};

    std::unordered_set<std::uint64_t>
        frameModels_;

    std::unordered_set<std::uint64_t>
        frameTextures_;
};

}
