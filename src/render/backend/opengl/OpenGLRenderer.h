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

#include "render/camera/Camera.h"
#include "render/model/RenderModel.h"
#include "render/scene/RenderScene.h"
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

    enum class PolygonMode {
        Fill,
        Wireframe
    };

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
        SkinningMode skinning = SkinningMode::Automatic;
        DiagnosticPass diagnostic = DiagnosticPass::Color;
        std::vector<IdentificationRange>* identification = nullptr;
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
        std::size_t geometryUploadBytes = 0;
        std::size_t poseUploadBytes = 0;
        std::uint64_t poseFallbacks = 0;

        std::size_t residentModels = 0;
        std::size_t residentTextures = 0;
        std::size_t residentMeshBytes = 0;
        std::size_t residentTextureBytes = 0;
        std::size_t shadowMapBytes = 0;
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
    FrameStats render(
        const RenderScene& scene,
        const FrameOptions& options
    );

private:
    struct PoseUniforms {
        GLint mode = -1;
        GLint rigid = -1;
    };

    void beginFrame(
        const Camera& camera,
        const Environment* environment,
        const FrameOptions& options
    );

    void setCameraView(const Camera& camera);

    void drawModel(
        const std::shared_ptr<const RenderModel>& model,
        const eld::math::Mat4& modelMatrix,
        const Pose* pose,
        std::size_t objectIndex,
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
    void uploadPosePalettes(const RenderScene& scene);
    void bindPose(const PoseUniforms& uniforms, const Pose* pose, std::size_t meshIndex);
    static void prepareShadowMesh(GpuMesh& gpuMesh, const RenderMesh& mesh, const RenderModel& model);
    void initializeShadowMap();
    void renderShadowMap(const RenderScene& scene, const eld::math::Vec3& sunlightDirection);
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

    const GpuModel& ensureModel(const std::shared_ptr<const RenderModel>& model);

    GpuTexture& ensureTexture(const std::shared_ptr<const Texture>& resource);

    void collectRetiredResources();

    void destroyGpuModel(
        GpuModel& model
    );

    const Style style_;
    const SDL_GLContext context_;

    // Track uploads by shared ownership without extending the model lifetime.
    std::map<std::weak_ptr<const RenderModel>, GpuModel, std::owner_less<>> modelCache_;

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
    FrameStats stats_{};

    std::unordered_set<const RenderModel*> frameModels_;

    std::unordered_set<const Texture*> frameTextures_;
};

}
