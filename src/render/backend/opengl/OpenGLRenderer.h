#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <glad/gl.h>
#include <SDL3/SDL_video.h>

#include "math/Mat4.h"
#include "math/Vec4.h"

#include "render/RenderSettings.h"
#include "render/camera/Viewport.h"
#include "render/debug/RenderStats.h"
#include "render/pipeline/RenderPass.h"
#include "render/camera/Camera.h"
#include "render/model/Model.h"
#include "render/scene/Scene.h"
#include "render/scene/Transform.h"
#include "render/texture/Texture.h"

namespace eld::render { struct MeshPose; }

namespace eld::render::opengl {

class OpenGLRenderer {
public:
    enum class Style {
        LitWorld,
        UnlitPreview
    };

    using PolygonMode = eld::render::PolygonMode;

    enum class SkinningMode { Automatic, Shader, Cpu };

    enum class DiagnosticPass { Color, Normals, Identifiers };

    struct IdentificationRange {
        std::uint32_t firstId; // Zero is the background.
        std::size_t object;
        std::size_t mesh;
        std::optional<std::uint32_t> material;
        std::uint32_t firstIndex;
        std::uint32_t triangleCount;
    };

    struct FrameOptions {
        PolygonMode polygonMode = PolygonMode::Fill;
        eld::math::Vec4 clearColor;
        bool shadows = true;
        bool textures = true;
        bool backfaceCulling = false;
        bool unlit = false;
        SkinningMode skinning = SkinningMode::Automatic;
        DiagnosticPass diagnostic = DiagnosticPass::Color;
        std::vector<IdentificationRange>* identification = nullptr;
    };

    // The current OpenGL context must outlive the renderer.
    explicit OpenGLRenderer(Style style);

    ~OpenGLRenderer();

    OpenGLRenderer(
        const OpenGLRenderer&
    ) = delete;

    OpenGLRenderer& operator=(
        const OpenGLRenderer&
    ) = delete;

    // Draws into the bound framebuffer in the same context used at construction.
    RenderStats render(
        const Scene& scene, const Camera& camera, Viewport viewport,
        const FrameOptions& options
    );

private:
    struct PoseUniforms {
        GLint mode = -1;
        GLint rigid = -1;
    };

    void beginFrame(
        const Camera& camera, Viewport viewport,
        const Environment* environment,
        const FrameOptions& options
    );

    void setCameraView(const Camera& camera, Viewport viewport);

    void drawModel(
        const std::shared_ptr<const Model>& model,
        const eld::math::Mat4& modelMatrix,
        const Pose* pose,
        std::size_t objectIndex,
        RenderPass pass, bool continuation,
        const FrameOptions& options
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
        GLuint influences = 0;

        GLsizei indexCount = 0;
        std::optional<ModelBounds> shadowBounds;
        std::vector<ShadowRange> shadowRanges;
    };

    struct GpuModel {
        std::vector<GpuMesh> meshes;
        std::size_t bytes = 0;
    };

    struct GpuTexture {
        GLuint id = 0;
        std::size_t bytes = 0;
        GLsizei width = 0;
        GLsizei height = 0;
        bool hasMipmaps = false;
    };

    void initializeProgram();
    static GLuint createProgram(const char* vertexSource, const char* fragmentSource);
    std::string poseVertexSource(std::string_view body) const;
    static PoseUniforms poseUniforms(GLuint program);
    void uploadPosePalettes(const Scene& scene);
    void bindPose(const PoseUniforms& uniforms, const Pose* pose, std::size_t meshIndex);
    static void prepareShadowMesh(GpuMesh& gpuMesh, const Mesh& mesh, const Model& model);
    void initializeShadowMap();
    void renderShadowMap(const Scene& scene, const Camera& camera, bool textures, const eld::math::Vec3& sunlightDirection);
    void destroyShadowMap();
    std::size_t shadowMapBytes() const;

    GLuint shadowProgram_ = 0;
    GLuint shadowFramebuffer_ = 0;
    GLuint shadowTexture_ = 0;
    GLint shadowMvpLocation_ = -1;
    GLint casterMaskedLocation_ = -1;
    GLint casterHasTextureLocation_ = -1;
    GLint casterTextureLocation_ = -1;
    PoseUniforms shadowPose_;

    eld::math::Mat4 shadowViewProjection_;
    GLint shadowsEnabledLocation_ = -1;
    GLint shadowMatrixLocation_ = -1;
    GLint shadowSamplerLocation_ = -1;
    bool shadowsEnabled_ = false;

    const GpuModel& ensureModel(const std::shared_ptr<const Model>& model);

    GpuTexture& ensureTexture(const std::shared_ptr<const Texture>& resource);

    void collectRetiredResources();

    void destroyGpuModel(
        GpuModel& model
    );

    const Style style_;
    const SDL_GLContext context_;

    // Track uploads by shared ownership without extending the model lifetime.
    std::map<std::weak_ptr<const Model>, GpuModel, std::owner_less<>> modelCache_;

    std::map<std::weak_ptr<const Texture>, GpuTexture, std::owner_less<>> textureCache_;

    GLuint program_ = 0;
    GLuint paletteBuffer_ = 0;
    std::size_t paletteLimit_ = 0;
    std::size_t paletteAlignment_ = 0;
    std::unordered_map<const MeshPose*, GLintptr> paletteOffsets_;
    bool softwareDriver_ = false;
    PoseUniforms mainPose_;
    GLint currentPoseMode_ = 0;

    GLint diagnosticLocation_ = -1;
    GLint identifierBaseLocation_ = -1;
    GLint diagnosticNormalMatrixLocation_ = -1;

    GLint transformLocation_ = -1;
    GLint viewLocation_ = -1;
    GLint projectionLocation_ = -1;

    GLint textureLocation_ = -1;
    GLint hasTextureLocation_ = -1;
    GLint alphaModeLocation_ = -1;
    GLint unlitLocation_ = -1;
    GLint environmentEnabledLocation_ = -1;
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
    static void configureTextureSampler(const Sampler& sampler, bool pixelMipmaps);

    bool environmentEnabled_ = false;
    bool pixelMipmaps_ = false;
    RenderStats stats_{};

    std::unordered_set<const Model*> frameModels_;

    std::unordered_set<const Texture*> frameTextures_;
};

}
