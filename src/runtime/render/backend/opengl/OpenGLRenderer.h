#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <glad/gl.h>
#include <SDL3/SDL_video.h>

#include "math/Mat4.h"
#include "math/Vec4.h"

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
    enum class Style {
        LitWorld,
        UnlitPreview
    };

    enum class PolygonMode {
        Fill,
        Wireframe
    };

    enum class WorldPreset {
        Classic,
        EnhancedClassic
    };

    enum class WorldTextureFilter {
        Material,
        PixelMipmaps
    };

    struct FrameOptions {
        PolygonMode polygonMode = PolygonMode::Fill;
        eld::math::Vec4 clearColor;
        WorldPreset worldPreset = WorldPreset::Classic;
        WorldTextureFilter worldTextureFilter = WorldTextureFilter::PixelMipmaps;
        float waterTimeSeconds = 0.0f;
        bool shadows = true;
    };

    struct FrameStats {
        std::uint64_t objects = 0;
        std::uint64_t meshes = 0;
        std::uint64_t sectionsDrawn = 0;

        std::uint64_t drawCalls = 0;
        std::uint64_t triangles = 0;
        std::uint64_t shadowDrawCalls = 0;
        std::uint64_t shadowTriangles = 0;

        std::uint64_t uniqueModels = 0;
        std::uint64_t uniqueTextures = 0;

        std::uint64_t drawTextureBinds = 0;
        std::uint64_t samplerConfigurations = 0;

        std::uint64_t modelUploads = 0;
        std::uint64_t textureUploads = 0;
        std::uint64_t modelReleases = 0;
        std::uint64_t textureReleases = 0;

        std::uint64_t staleModels = 0;
        std::uint64_t staleTextures = 0;

        std::size_t residentModels = 0;
        std::size_t residentTextures = 0;
        std::size_t residentMeshBytes = 0;
        std::size_t residentTextureBytes = 0;
        std::size_t shadowMapBytes = 0;
    };

    // The managers and the current OpenGL context must outlive the renderer.
    OpenGLRenderer(
        const ModelManager& models,
        const TextureManager& textures,
        Style style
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
        const FrameOptions& options
    );

private:
    void beginFrame(
        const Camera& camera,
        const FrameOptions& options
    );

    void setLitWorldCamera(const Camera& camera);

    void drawModel(
        ModelHandle handle,
        const ModelResource& model,
        const eld::math::Mat4& modelMatrix
    );

    void endFrame();

    struct ShadowRange {
        std::uint32_t firstIndex;
        std::uint32_t indexCount;
        std::optional<std::uint32_t> maskMaterial;
    };

    struct GpuMesh {
        GLuint vao = 0;
        GLuint vbo = 0;
        GLuint ebo = 0;

        GLsizei indexCount = 0;
        eld::math::Vec3 shadowCenter;
        float shadowRadius = 0.0f;
        std::vector<ShadowRange> shadowRanges;
    };

    struct GpuModel {
        ModelHandle handle;
        std::vector<GpuMesh> meshes;
        std::size_t bytes = 0;
    };

    struct GpuTexture {
        TextureHandle handle;
        GLuint id = 0;
        std::size_t bytes = 0;
        GLsizei width = 0;
        GLsizei height = 0;
        bool hasMipmaps = false;
    };

    static const eld::math::Vec3 SunDirection;
    static GLuint createProgram(const char* vertexSource, const char* fragmentSource);
    static void prepareShadowMesh(GpuMesh& gpuMesh, const RenderMesh& mesh, const ModelResource& model);
    void initializeShadowMap();
    void renderShadowMap(const RenderScene& scene);
    void destroyShadowMap();
    std::size_t shadowMapBytes() const;

    GLuint shadowProgram_ = 0;
    GLuint shadowFramebuffer_ = 0;
    GLuint shadowTexture_ = 0;
    GLint shadowMvpLocation_ = -1;
    GLint casterMaskedLocation_ = -1;
    GLint casterHasTextureLocation_ = -1;
    GLint casterTextureLocation_ = -1;

    eld::math::Mat4 shadowViewProjection_;
    GLint shadowsEnabledLocation_ = -1;
    GLint shadowMatrixLocation_ = -1;
    GLint shadowSamplerLocation_ = -1;
    bool shadowsEnabled_ = false;

    const GpuModel& ensureModel(
        ModelHandle handle,
        const ModelResource& model
    );

    GpuTexture& ensureTexture(
        TextureHandle handle
    );

    void collectRetiredResources();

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
    const Style style_;
    const SDL_GLContext context_;

    std::unordered_map<
        std::uint64_t,
        GpuModel
    > modelCache_;

    std::unordered_map<
        std::uint64_t,
        GpuTexture
    > textureCache_;

    GLuint program_ = 0;

    GLint transformLocation_ = -1;
    GLint viewLocation_ = -1;
    GLint projectionLocation_ = -1;

    GLint textureLocation_ = -1;
    GLint hasTextureLocation_ = -1;
    GLint alphaModeLocation_ = -1;
    GLint unlitLocation_ = -1;
    GLint enhancedLocation_ = -1;
    GLint sunlightLocation_ = -1;
    GLint ambientLightLocation_ = -1;
    GLint sunlightColorLocation_ = -1;
    GLint cameraPositionLocation_ = -1;
    GLint fogColorLocation_ = -1;
    GLint waterLocation_ = -1;
    GLint waterTimeLocation_ = -1;
    GLint baseColorLocation_ = -1;
    GLint depthBiasLocation_ = -1;

    eld::math::Mat4 previewView_{};
    eld::math::Mat4 previewProjection_{};
    float previewDepthRange_ = 1.0f;

    void ensureMipmaps(GpuTexture& texture);
    static void configureTextureSampler(const TextureSampler& sampler, bool pixelMipmaps);

    bool enhanced_ = false;
    bool pixelMipmaps_ = false;
    FrameStats stats_{};

    std::unordered_set<std::uint64_t>
        frameModels_;

    std::unordered_set<std::uint64_t>
        frameTextures_;
};

}
