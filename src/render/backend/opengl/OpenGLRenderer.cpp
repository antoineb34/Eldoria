#include "OpenGLRenderer.h"
#include "render/camera/LitWorldCamera.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "camera/Projection.h"
#include "render/model/Pose.h"
#include "scene/Transform.h"

namespace eld::render::opengl
{

    namespace
    {

        constexpr eld::math::Vec3 AmbientLight{0.69f, 0.73f, 0.77f};
        constexpr eld::math::Vec3 SunlightColor{0.43f, 0.37f, 0.30f};

        // Muted blue-grey haze keeps distant silhouettes and the original palette legible.
        constexpr eld::math::Vec3 FogColor{0.31f, 0.40f, 0.455f};

        bool outsideCameraFrustum(const ModelBounds& bounds, const eld::math::Mat4& modelMatrix,
                                  const Camera& camera, const LitWorldCamera& view)
        {
            enum ClipPlane : unsigned { Left = 1, Right = 2, Bottom = 4, Top = 8, Near = 16, Far = 32 };
            unsigned sharedPlanes = Left | Right | Bottom | Top | Near | Far;
            const float clipRange = camera.farPlane - camera.nearPlane;
            const float depthScale = (camera.farPlane + camera.nearPlane) / clipRange;
            const float depthOffset = (2.0f * camera.farPlane * camera.nearPlane) / clipRange;
            for (float x : {bounds.minimum.x, bounds.maximum.x})
            {
                for (float y : {bounds.minimum.y, bounds.maximum.y})
                {
                    for (float z : {bounds.minimum.z, bounds.maximum.z})
                    {
                        const auto point = modelMatrix.transformPoint({x, y, z});
                        const auto offset = point - camera.position;
                        const float horizontal = offset.dot(view.right) * view.horizontalProjectionScale;
                        const float vertical = offset.dot(view.up) * view.verticalProjectionScale;
                        const float depth = offset.dot(view.forward);
                        const float clipDepth = depthScale * depth - depthOffset;
                        if (!std::isfinite(horizontal) || !std::isfinite(vertical) || !std::isfinite(clipDepth))
                        {
                            return false;
                        }

                        // Leave a margin for rounding differences between the CPU and the shader.
                        const float margin = 0.0001f + 16.0f * std::numeric_limits<float>::epsilon() *
                            (std::abs(horizontal) + std::abs(vertical) + std::abs(depth) +
                             std::abs(point.x) + std::abs(point.y) + std::abs(point.z));
                        const unsigned planes = (horizontal < -depth - margin ? Left : 0u) |
                            (horizontal > depth + margin ? Right : 0u) |
                            (vertical < -depth - margin ? Bottom : 0u) |
                            (vertical > depth + margin ? Top : 0u) |
                            (clipDepth < -depth - margin ? Near : 0u) |
                            (clipDepth > depth + margin ? Far : 0u);
                        sharedPlanes &= planes;
                        if (sharedPlanes == 0)
                        {
                            return false;
                        }
                    }
                }
            }
            return true;
        }

        constexpr const char* PreviewVertexSource = R"GLSL(
layout(location = 0) in vec3 aPosition;
layout(location = 3) in vec2 aUv;
layout(location = 1) in vec4 aColor;

uniform mat4 uMvp;
uniform float uDepthBias;

out vec2 vUv;
out vec4 vColor;

void main() {
    gl_Position = uMvp * vec4(posePosition(aPosition), 1.0);
    gl_Position.z += uDepthBias * gl_Position.w;

    vUv = aUv;
    vColor = aColor;
}
)GLSL";

        constexpr const char* PreviewFragmentSource = R"GLSL(
#version 330 core

in vec2 vUv;
in vec4 vColor;

uniform vec4 uBaseColor;
uniform sampler2D uTexture;
uniform int uHasTexture;
uniform int uAlphaMode;

out vec4 fragColor;

void main() {
    vec4 sampled = vec4(1.0);

    if (uHasTexture != 0) {
        sampled = texture(uTexture, vUv);
    }

    vec4 color = vColor * uBaseColor * sampled;

    if (uAlphaMode == 1) {
        if (color.a < 0.5) {
            discard;
        }
        color.a = 1.0;
    }
    else if (uAlphaMode == 0) {
        color.a = 1.0;
    }

    if (color.a <= 0.0) {
        discard;
    }

    fragColor = color;
}
)GLSL";

        GLuint compileShader(
            GLenum type,
            const char *source)
        {
            const GLuint shader =
                glCreateShader(type);

            glShaderSource(
                shader,
                1,
                &source,
                nullptr);

            glCompileShader(shader);

            GLint success = GL_FALSE;

            glGetShaderiv(
                shader,
                GL_COMPILE_STATUS,
                &success);

            if (success == GL_TRUE)
            {
                return shader;
            }

            GLint length = 0;

            glGetShaderiv(
                shader,
                GL_INFO_LOG_LENGTH,
                &length);

            std::string log(
                static_cast<std::size_t>(length),
                '\0');

            if (length > 0)
            {
                glGetShaderInfoLog(
                    shader,
                    length,
                    nullptr,
                    log.data());
            }

            glDeleteShader(shader);

            throw std::runtime_error(
                "Shader compilation failed:\n" +
                log);
        }

    }

    const eld::math::Vec3 OpenGLRenderer::SunDirection =
        eld::math::Vec3{-0.52f, 0.84f, 0.33f}.normalized();

    OpenGLRenderer::OpenGLRenderer(Style style)
        : style_(style),
          context_(SDL_GL_GetCurrentContext())
    {
        if (context_ == nullptr)
        {
            throw std::runtime_error("OpenGLRenderer requires a current OpenGL context");
        }

        const int version =
            gladLoadGL(
                reinterpret_cast<GLADloadfunc>(
                    SDL_GL_GetProcAddress));

        if (version == 0)
        {
            throw std::runtime_error(
                "Failed to load OpenGL functions");
        }

        GLint maxBlockBytes = 0;
        GLint alignment = 0;
        glGetIntegerv(GL_MAX_UNIFORM_BLOCK_SIZE, &maxBlockBytes);
        glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &alignment);
        if (maxBlockBytes < static_cast<GLint>(sizeof(eld::math::Mat4)) || alignment < 1) {
            throw std::runtime_error("OpenGL context cannot supply a pose uniform block");
        }
        paletteLimit_ = std::min<std::size_t>(256, maxBlockBytes / sizeof(eld::math::Mat4));
        paletteAlignment_ = static_cast<std::size_t>(alignment);
        if (const auto* name = glGetString(GL_RENDERER)) {
            const std::string_view driver(reinterpret_cast<const char*>(name));
            softwareDriver_ = driver.find("llvmpipe") != std::string_view::npos ||
                              driver.find("softpipe") != std::string_view::npos ||
                              driver.find("SwiftShader") != std::string_view::npos ||
                              driver.find("Software Rasterizer") != std::string_view::npos;
        }

        const char *litVertexSource = R"(
        layout(location = 0) in vec3 aPosition;
        layout(location = 1) in vec4 aColor;
        layout(location = 2) in vec3 aNormal;
        layout(location = 3) in vec2 aUV;

        out vec4 vColor;
        out vec3 vNormal;
        out vec3 vWorldPosition;
        out vec4 vShadowPosition;
        uniform bool uEnhanced;
        uniform bool uShadowsEnabled;
        uniform mat4 uShadowMatrix;
        out vec2 vUV;

        uniform mat4 uModel;
        uniform mat4 uView;
        uniform mat4 uProjection;

        void main() {
            vec3 position = aPosition;
            vec3 normal = aNormal;
            if (uPoseMode != 0) {
                mat4 pose = modelPose();
                position = (pose * vec4(aPosition, 1.0)).xyz;
                normal = poseNormal(pose, aNormal);
            }
            vColor = aColor;
            vNormal =
                mat3(uModel) *
                normal;

            vUV = aUV;
            if (uEnhanced) {
                vWorldPosition = (uModel * vec4(position, 1.0)).xyz;
                if (uShadowsEnabled) {
                    vShadowPosition = uShadowMatrix * vec4(vWorldPosition, 1.0);
                }
            }

            gl_Position =
                uProjection *
                uView *
                uModel *
                vec4(
                    position,
                    1.0
                );
        }
    )";

        const char *litFragmentSource = R"(
        #version 330 core

        in vec4 vColor;
        in vec3 vNormal;
        in vec3 vWorldPosition;
        in vec4 vShadowPosition;
        in vec2 vUV;

        out vec4 FragColor;

        uniform sampler2D uTexture;
        uniform bool uHasTexture;
        uniform bool uUnlit;
        uniform bool uEnhanced;
        uniform vec3 uSunDirection;
        uniform vec3 uAmbientLight;
        uniform vec3 uSunlightColor;
        uniform vec3 uCameraPosition;
        uniform vec3 uFogColor;
        uniform bool uWater;
        uniform float uWaterTime;
        uniform bool uShadowsEnabled;
        uniform sampler2DShadow uShadowMap;

        float sunlightVisibility(float diffuse) {
            vec3 shadow = vShadowPosition.xyz * 0.5 + 0.5;
            float edge = max(abs(vShadowPosition.x), abs(vShadowPosition.y));
            if (edge >= 1.0 || shadow.z <= 0.0 || shadow.z >= 1.0) {
                return 1.0;
            }
            float bias = mix(0.00135, 0.00035, diffuse);
            float lit = texture(uShadowMap, vec3(shadow.xy, shadow.z - bias));
            return mix(lit, 1.0, smoothstep(0.79, 1.0, edge));
        }
        uniform int uAlphaMode;

        void main() {
            float brightness =
                1.0;

            if (!uEnhanced && !uUnlit)
            {
                vec3 lightDirection =
                    normalize(
                        vec3(
                            0.5,
                            1.0,
                            0.4
                        )
                    );

                vec3 normal =
                    normalize(vNormal);

                float diffuse =
                    max(
                        dot(
                            normal,
                            lightDirection
                        ),
                        0.0
                    );

                brightness =
                    0.60 +
                    diffuse * 0.50f;
            }

            vec4 sampled =
                uHasTexture
                    ? texture(
                          uTexture,
                          vUV
                      )
                    : vec4(1.0);

            vec4 surfaceColor =
                vColor * sampled;

            if (uAlphaMode == 1)
            {
                if (surfaceColor.a < 0.5)
                {
                    discard;
                }

                surfaceColor.a = 1.0;
            }
            else if (uAlphaMode == 0)
            {
                surfaceColor.a = 1.0;
            }

            if (surfaceColor.a <= 0.0)
            {
                discard;
            }

            if (uEnhanced) {
                float diffuse = max(dot(normalize(vNormal), uSunDirection), 0.0);
                vec3 sunlight = uSunlightColor * diffuse;
                vec3 lighting = uAmbientLight + sunlight;
                if (uUnlit) {
                    // Keep the existing terrain bake and gently tint its light.
                    lighting = mix(vec3(1.0), lighting, 0.25);
                }
                if (uShadowsEnabled && diffuse > 0.0) {
                    // Preserve some sky fill, even at full shadow coverage.
                    float shade = 1.0 - sunlightVisibility(diffuse);
                    lighting = max(lighting - shade * sunlight * (uUnlit ? 0.68 : 0.78), vec3(0.0));
                }
                float fog = 0.66 * smoothstep(21.0, 105.0, distance(vWorldPosition, uCameraPosition));
                vec3 color = surfaceColor.rgb * lighting;
                if (uWater) {
                    // World-space bands cross tile boundaries without sliding the old texels.
                    vec2 point = vWorldPosition.xz;
                    float ripple = sin(dot(point, vec2(2.9, 1.4)) + uWaterTime * 0.78539816) *
                                   cos(dot(point, vec2(-1.1, 3.5)) - uWaterTime * 1.57079633);
                    vec3 viewDirection = normalize(uCameraPosition - vWorldPosition);
                    float grazing = 1.0 - clamp(viewDirection.y, 0.0, 1.0);
                    color = mix(color * (1.035 + 0.095 * ripple),
                                vec3(0.43, 0.53, 0.60), 0.12 + 0.17 * grazing * grazing);
                }
                FragColor = vec4(mix(color, uFogColor, fog), surfaceColor.a);
            } else {
                FragColor = vec4(surfaceColor.rgb * brightness, surfaceColor.a);
            }
        }
    )";

        const bool preview = style_ == Style::UnlitPreview;
        const auto vertexSource = poseVertexSource(preview ? PreviewVertexSource : litVertexSource);
        program_ = createProgram(vertexSource.c_str(),
                                 preview ? PreviewFragmentSource : litFragmentSource);
        try {
            mainPose_ = poseUniforms(program_);
        } catch (...) {
            glDeleteProgram(program_);
            throw;
        }

        transformLocation_ = glGetUniformLocation(program_, preview ? "uMvp" : "uModel");
        textureLocation_ = glGetUniformLocation(program_, "uTexture");
        hasTextureLocation_ = glGetUniformLocation(program_, "uHasTexture");
        alphaModeLocation_ = glGetUniformLocation(program_, "uAlphaMode");

        bool styleUniformsFound = false;
        if (preview)
        {
            baseColorLocation_ = glGetUniformLocation(program_, "uBaseColor");
            depthBiasLocation_ = glGetUniformLocation(program_, "uDepthBias");
            styleUniformsFound = baseColorLocation_ >= 0 && depthBiasLocation_ >= 0;
        }
        else
        {
            viewLocation_ = glGetUniformLocation(program_, "uView");
            projectionLocation_ = glGetUniformLocation(program_, "uProjection");
            unlitLocation_ = glGetUniformLocation(program_, "uUnlit");
            enhancedLocation_ = glGetUniformLocation(program_, "uEnhanced");
            sunlightLocation_ = glGetUniformLocation(program_, "uSunDirection");
            ambientLightLocation_ = glGetUniformLocation(program_, "uAmbientLight");
            sunlightColorLocation_ = glGetUniformLocation(program_, "uSunlightColor");
            cameraPositionLocation_ = glGetUniformLocation(program_, "uCameraPosition");
            fogColorLocation_ = glGetUniformLocation(program_, "uFogColor");
            waterLocation_ = glGetUniformLocation(program_, "uWater");
            waterTimeLocation_ = glGetUniformLocation(program_, "uWaterTime");
            shadowsEnabledLocation_ = glGetUniformLocation(program_, "uShadowsEnabled");
            shadowMatrixLocation_ = glGetUniformLocation(program_, "uShadowMatrix");
            shadowSamplerLocation_ = glGetUniformLocation(program_, "uShadowMap");
            styleUniformsFound = viewLocation_ >= 0 && projectionLocation_ >= 0 &&
                unlitLocation_ >= 0 && enhancedLocation_ >= 0 && sunlightLocation_ >= 0 &&
                ambientLightLocation_ >= 0 && sunlightColorLocation_ >= 0 &&
                cameraPositionLocation_ >= 0 && fogColorLocation_ >= 0 &&
                waterLocation_ >= 0 && waterTimeLocation_ >= 0 && shadowsEnabledLocation_ >= 0 &&
                shadowMatrixLocation_ >= 0 && shadowSamplerLocation_ >= 0;
        }

        if (!styleUniformsFound || transformLocation_ < 0 || textureLocation_ < 0 ||
            hasTextureLocation_ < 0 || alphaModeLocation_ < 0)
        {
            glDeleteProgram(program_);
            throw std::runtime_error("OpenGL renderer shader uniforms are incomplete");
        }

        glEnable(GL_DEPTH_TEST);
        glDepthFunc(preview ? GL_LEQUAL : GL_LESS);
        if (preview)
        {
            glCullFace(GL_BACK);
            glFrontFace(GL_CCW);
        }

        glBlendFunc(
            GL_SRC_ALPHA,
            GL_ONE_MINUS_SRC_ALPHA);
    }

    GLuint OpenGLRenderer::createProgram(const char* vertexSource, const char* fragmentSource)
    {
        const GLuint vertexShader = compileShader(GL_VERTEX_SHADER, vertexSource);
        GLuint fragmentShader = 0;

        try
        {
            fragmentShader =
                compileShader(
                    GL_FRAGMENT_SHADER,
                    fragmentSource);
        }
        catch (...)
        {
            glDeleteShader(
                vertexShader);

            throw;
        }

        const GLuint program = glCreateProgram();

        glAttachShader(
            program,
            vertexShader);

        glAttachShader(
            program,
            fragmentShader);

        glLinkProgram(
            program);

        glDeleteShader(
            vertexShader);

        glDeleteShader(
            fragmentShader);

        GLint success = GL_FALSE;

        glGetProgramiv(
            program,
            GL_LINK_STATUS,
            &success);

        if (success != GL_TRUE)
        {
            GLint length = 0;

            glGetProgramiv(
                program,
                GL_INFO_LOG_LENGTH,
                &length);

            std::string log(
                static_cast<std::size_t>(
                    length),
                '\0');

            if (length > 0)
            {
                glGetProgramInfoLog(
                    program,
                    length,
                    nullptr,
                    log.data());
            }

            glDeleteProgram(program);
            throw std::runtime_error(
                "Shader program linking failed:\n" +
                log);
        }

        return program;
    }

    OpenGLRenderer::~OpenGLRenderer()
    {
        if (SDL_GL_GetCurrentContext() != context_)
        {
            // The context owns these names and releases them when it is destroyed.
            SDL_LogWarn(SDL_LOG_CATEGORY_RENDER, "OpenGL renderer destroyed without its context current");
            return;
        }

        for (
            auto &[key, model] :
            modelCache_)
        {
            (void)key;

            destroyGpuModel(
                model);
        }

        for (
            auto &[key, texture] :
            textureCache_)
        {
            (void)key;

            glDeleteTextures(1, &texture.id);
        }

        destroyShadowMap();
        if (paletteBuffer_) {
            glDeleteBuffers(1, &paletteBuffer_);
        }
        if (program_ != 0)
        {
            glDeleteProgram(
                program_);
        }
    }

    void OpenGLRenderer::collectRetiredResources()
    {
        for (auto it = modelCache_.begin(); it != modelCache_.end();)
        {
            if (!it->first.expired())
            {
                stats_.residentMeshBytes += it->second.bytes;
                ++it;
            }
            else
            {
                destroyGpuModel(it->second);
                it = modelCache_.erase(it);
                ++stats_.modelReleases;
            }
        }

        for (auto it = textureCache_.begin(); it != textureCache_.end();)
        {
            if (!it->first.expired())
            {
                stats_.residentTextureBytes += it->second.bytes;
                ++it;
            }
            else
            {
                glDeleteTextures(1, &it->second.id);
                it = textureCache_.erase(it);
                ++stats_.textureReleases;
            }
        }

        stats_.residentModels = modelCache_.size();
        stats_.residentTextures = textureCache_.size();
    }

    void OpenGLRenderer::destroyGpuModel(
        GpuModel &model)
    {
        for (
            GpuMesh &mesh :
            model.meshes)
        {
            if (mesh.influences != 0) {
                glDeleteBuffers(1, &mesh.influences);
            }
            if (mesh.ebo != 0)
            {
                glDeleteBuffers(
                    1,
                    &mesh.ebo);
            }

            if (mesh.vbo != 0)
            {
                glDeleteBuffers(
                    1,
                    &mesh.vbo);
            }

            if (mesh.vao != 0)
            {
                glDeleteVertexArrays(
                    1,
                    &mesh.vao);
            }
        }
    }

    const OpenGLRenderer::GpuModel &
    OpenGLRenderer::ensureModel(const std::shared_ptr<const RenderModel>& model)
    {
        const auto existing = modelCache_.find(model);

        if (
            existing !=
            modelCache_.end())
        {
            return existing->second;
        }

        constexpr auto maxDrawCount =
            static_cast<std::size_t>(std::numeric_limits<GLsizei>::max());
        if (std::any_of(model->meshes.begin(), model->meshes.end(), [maxDrawCount](const RenderMesh &mesh)
        {
            return mesh.vertices.size() > maxDrawCount || mesh.indices.size() > maxDrawCount;
        }))
        {
            throw std::overflow_error("Render mesh is too large for OpenGL draw counts");
        }

        auto entry = modelCache_.try_emplace(model).first;
        auto &gpuModel = entry->second;

        try
        {
            gpuModel.meshes.reserve(model->meshes.size());
            for (const auto &mesh : model->meshes)
            {
                constexpr GLsizei stride = 12 * sizeof(float);
                std::vector<float> vertices;
                vertices.reserve(mesh.vertices.size() * 12);
                for (const auto &vertex : mesh.vertices)
                {
                    vertices.insert(vertices.end(), {
                        vertex.position.x, vertex.position.y, vertex.position.z,
                        vertex.color.x, vertex.color.y, vertex.color.z, vertex.color.w,
                        vertex.normal.x, vertex.normal.y, vertex.normal.z,
                        vertex.uv.x, vertex.uv.y
                    });
                }

                auto &gpuMesh = gpuModel.meshes.emplace_back();
                gpuMesh.indexCount = static_cast<GLsizei>(mesh.indices.size());
                if (style_ == Style::LitWorld)
                {
                    prepareShadowMesh(gpuMesh, mesh, *model);
                }

                glGenVertexArrays(1, &gpuMesh.vao);
                glBindVertexArray(gpuMesh.vao);
                glGenBuffers(1, &gpuMesh.vbo);
                glBindBuffer(GL_ARRAY_BUFFER, gpuMesh.vbo);
                glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(float),
                             vertices.data(), GL_STATIC_DRAW);
                glGenBuffers(1, &gpuMesh.ebo);
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gpuMesh.ebo);
                glBufferData(GL_ELEMENT_ARRAY_BUFFER, mesh.indices.size() * sizeof(std::uint32_t),
                             mesh.indices.data(), GL_STATIC_DRAW);

                glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, nullptr);
                glEnableVertexAttribArray(0);
                glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, stride,
                                      reinterpret_cast<const void *>(3 * sizeof(float)));
                glEnableVertexAttribArray(1);
                glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, stride,
                                      reinterpret_cast<const void *>(7 * sizeof(float)));
                glEnableVertexAttribArray(2);
                glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, stride,
                                      reinterpret_cast<const void *>(10 * sizeof(float)));
                glEnableVertexAttribArray(3);

                if (!mesh.influences.empty()) {
                    glGenBuffers(1, &gpuMesh.influences);
                    glBindBuffer(GL_ARRAY_BUFFER, gpuMesh.influences);
                    const auto bytes = mesh.influences.size() * sizeof(SkinInfluences);
                    glBufferData(GL_ARRAY_BUFFER, bytes, mesh.influences.data(), GL_STATIC_DRAW);
                    glVertexAttribIPointer(4, 4, GL_UNSIGNED_SHORT, sizeof(SkinInfluences),
                                           reinterpret_cast<const void*>(offsetof(SkinInfluences, joints)));
                    glEnableVertexAttribArray(4);
                    glVertexAttribPointer(5, 4, GL_FLOAT, GL_FALSE, sizeof(SkinInfluences),
                                          reinterpret_cast<const void*>(offsetof(SkinInfluences, weights)));
                    glEnableVertexAttribArray(5);
                    gpuModel.bytes += bytes;
                }

                glBindVertexArray(0);
                glBindBuffer(GL_ARRAY_BUFFER, 0);

                if (const auto error = glGetError(); error != GL_NO_ERROR)
                {
                    throw std::runtime_error(
                        "OpenGL error " + std::to_string(error) +
                        " uploading model mesh " + std::to_string(gpuModel.meshes.size() - 1));
                }

                gpuModel.bytes += vertices.size() * sizeof(float) +
                    mesh.indices.size() * sizeof(std::uint32_t);
            }
        }
        catch (...)
        {
            destroyGpuModel(gpuModel);
            modelCache_.erase(entry);
            throw;
        }

        ++stats_.modelUploads;
        stats_.geometryUploadBytes += gpuModel.bytes;
        ++stats_.residentModels;
        stats_.residentMeshBytes += gpuModel.bytes;
        return gpuModel;
    }

    OpenGLRenderer::GpuTexture& OpenGLRenderer::ensureTexture(const std::shared_ptr<const Texture>& resource)
    {
        if (const auto existing = textureCache_.find(resource); existing != textureCache_.end())
        {
            return existing->second;
        }

        if (resource->width > std::numeric_limits<GLsizei>::max() ||
            resource->height > std::numeric_limits<GLsizei>::max())
        {
            throw std::overflow_error("Texture dimensions are too large for OpenGL");
        }

        const auto entry =
            textureCache_.try_emplace(
                resource, GpuTexture{0, resource->rgba.size(),
                                     static_cast<GLsizei>(resource->width),
                                     static_cast<GLsizei>(resource->height)}).first;
        auto &texture = entry->second;

        glGenTextures(1, &texture.id);
        glBindTexture(GL_TEXTURE_2D, texture.id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8,
                     texture.width, texture.height,
                     0, GL_RGBA, GL_UNSIGNED_BYTE, resource->rgba.data());

        if (const auto error = glGetError(); error != GL_NO_ERROR)
        {
            glDeleteTextures(1, &texture.id);
            textureCache_.erase(entry);
            throw std::runtime_error(
                "OpenGL error " + std::to_string(error) +
                " uploading " + std::to_string(resource->width) + "x" +
                std::to_string(resource->height) + " texture");
        }

        ++stats_.textureUploads;
        ++stats_.residentTextures;
        stats_.residentTextureBytes += texture.bytes;
        return texture;
    }

    void OpenGLRenderer::configureTextureSampler(const Sampler &sampler, bool pixelMipmaps)
    {
        const GLint filter = sampler.filter == TextureFilter::Linear ? GL_LINEAR : GL_NEAREST;
        const GLint wrapU = sampler.addressU == TextureAddressMode::Clamp ? GL_CLAMP_TO_EDGE : GL_REPEAT;
        const GLint wrapV = sampler.addressV == TextureAddressMode::Clamp ? GL_CLAMP_TO_EDGE : GL_REPEAT;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, pixelMipmaps ? GL_NEAREST_MIPMAP_LINEAR : filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrapU);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrapV);
    }

    void OpenGLRenderer::ensureMipmaps(GpuTexture &texture)
    {
        if (texture.hasMipmaps)
        {
            return;
        }

        glGenerateMipmap(GL_TEXTURE_2D);
        if (const GLenum error = glGetError(); error != GL_NO_ERROR)
        {
            throw std::runtime_error("OpenGL error " + std::to_string(error) +
                " generating mipmaps for texture " + std::to_string(texture.id));
        }

        auto width = texture.width;
        auto height = texture.height;
        while (width > 1 || height > 1)
        {
            width = std::max(1, width / 2);
            height = std::max(1, height / 2);
            const auto levelBytes = static_cast<std::size_t>(width) * height * 4;
            texture.bytes += levelBytes;
            stats_.residentTextureBytes += levelBytes;
        }
        texture.hasMipmaps = true;
    }

    OpenGLRenderer::FrameStats OpenGLRenderer::render(
        const RenderScene &submitted,
        const FrameOptions &options)
    {
        if (SDL_GL_GetCurrentContext() != context_)
        {
            throw std::runtime_error("OpenGLRenderer called without its context current");
        }

        stats_ = {};
        stats_.shadowMapBytes = shadowMapBytes();
        frameModels_.clear();
        frameTextures_.clear();
        paletteOffsets_.clear();
        collectRetiredResources();

        std::optional<RenderScene> fallback;
        bool hasPoses = false;
        const bool cpuPoses = options.skinning == SkinningMode::Cpu ||
                              (options.skinning == SkinningMode::Automatic && softwareDriver_);
        for (std::size_t index = 0; index < submitted.objects.size(); ++index) {
            const auto& object = submitted.objects[index];
            if (!object.visible || !object.pose) {
                continue;
            }
            object.pose->requireModel(object.model);
            if (cpuPoses || std::ranges::any_of(object.pose->meshes(), [this](const auto& mesh) {
                    return mesh.palette.size() > paletteLimit_;
                })) {
                if (!fallback) {
                    fallback = submitted;
                }
                auto& draw = fallback->objects[index];
                draw.model = deformModel(object.model, *object.pose);
                draw.pose.reset();
                ++stats_.poseFallbacks;
            } else {
                hasPoses = true;
            }
        }
        const auto& scene = fallback ? *fallback : submitted;

        if (scene.camera.viewportWidth == 0 || scene.camera.viewportHeight == 0)
        {
            return stats_;
        }
        if (hasPoses) {
            uploadPosePalettes(scene);
        }

        enhanced_ = style_ == Style::LitWorld && options.worldPreset == WorldPreset::EnhancedClassic;
        shadowsEnabled_ = enhanced_ && options.shadows && options.polygonMode == PolygonMode::Fill;
        if (shadowsEnabled_)
        {
            renderShadowMap(scene);
        }

        beginFrame(scene.camera, options);
        currentPoseMode_ = 0;
        glUniform1i(mainPose_.mode, 0);
        const auto view = style_ == Style::LitWorld
            ? std::optional{buildLitWorldCamera(scene.camera)} : std::nullopt;

        const GLenum sceneDepthFunc = style_ == Style::UnlitPreview ? GL_LEQUAL : GL_LESS;
        bool drawingOverlays = false;
        try
        {
            const auto drawObject = [&](const RenderObject& object) {
                if (const auto& model = object.model) {
                    const auto matrix = buildModelMatrix(object.transform);
                    const auto& bounds = object.pose ? object.pose->bounds() : model->bounds;
                    if (view && bounds && outsideCameraFrustum(*bounds, matrix, scene.camera, *view)) {
                        return;
                    }
                    drawModel(model, matrix, object.pose.get());
                } else {
                    ++stats_.staleModels;
                }
            };
            bool hasOverlays = false;
            for (const auto& object : scene.objects) {
                if (!object.visible) {
                    continue;
                }
                if (object.overlay) {
                    hasOverlays = true;
                } else {
                    drawObject(object);
                }
            }
            if (hasOverlays) {
                drawingOverlays = true;
                glDepthFunc(GL_LEQUAL);
                for (const auto& object : scene.objects) {
                    if (object.visible && object.overlay) {
                        drawObject(object);
                    }
                }
                glDepthFunc(sceneDepthFunc);
            }
        }
        catch (...)
        {
            if (drawingOverlays) {
                glDepthFunc(sceneDepthFunc);
            }
            endFrame();
            throw;
        }

        endFrame();
        return stats_;
    }

    void OpenGLRenderer::beginFrame(
        const Camera &camera,
        const FrameOptions &options)
    {
        glViewport(
            0,
            0,
            static_cast<GLsizei>(
                camera.viewportWidth),
            static_cast<GLsizei>(
                camera.viewportHeight));

        pixelMipmaps_ = enhanced_ && options.worldTextureFilter == WorldTextureFilter::PixelMipmaps;
        const auto color = enhanced_
            ? eld::math::Vec4{FogColor.x, FogColor.y, FogColor.z, options.clearColor.w}
            : options.clearColor;
        glClearColor(color.x, color.y, color.z, color.w);
        if (style_ == Style::UnlitPreview)
        {
            glEnable(GL_DEPTH_TEST);
            glDepthMask(GL_TRUE);
        }
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        glUseProgram(program_);
        if (style_ == Style::UnlitPreview)
        {
            previewView_ = buildViewMatrix(camera);
            previewProjection_ = buildProjectionMatrix(camera);
            previewDepthRange_ = std::max(camera.farPlane - camera.nearPlane, 1.0f);
        }
        else
        {
            setLitWorldCamera(camera);
            glUniform1i(enhancedLocation_, enhanced_);
            glUniform1i(shadowsEnabledLocation_, shadowsEnabled_);
            glUniform1i(shadowSamplerLocation_, 1);
            if (shadowsEnabled_)
            {
                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, shadowTexture_);
                glUniformMatrix4fv(shadowMatrixLocation_, 1, GL_FALSE, &shadowViewProjection_.m[0][0]);
            }
            if (enhanced_)
            {
                glUniform3f(sunlightLocation_, SunDirection.x, SunDirection.y, SunDirection.z);
                glUniform3f(ambientLightLocation_, AmbientLight.x, AmbientLight.y, AmbientLight.z);
                glUniform3f(sunlightColorLocation_, SunlightColor.x, SunlightColor.y, SunlightColor.z);
                glUniform3f(cameraPositionLocation_, camera.position.x, camera.position.y, camera.position.z);
                glUniform3f(fogColorLocation_, FogColor.x, FogColor.y, FogColor.z);
                glUniform1f(waterTimeLocation_, options.waterTimeSeconds);
            }
        }

        glActiveTexture(GL_TEXTURE0);
        glUniform1i(textureLocation_, 0);
        glPolygonMode(
            GL_FRONT_AND_BACK,
            options.polygonMode == PolygonMode::Wireframe ? GL_LINE : GL_FILL);
    }

    void OpenGLRenderer::setLitWorldCamera(const Camera &camera)
    {
        // --------------------------------------------------------
        // VIEW
        //
        // Client camera convention:
        // yaw = 0, pitch = 0
        //     -> look toward negative Z.
        // --------------------------------------------------------

        const auto [right, up, forward, horizontalScale, verticalScale] = buildLitWorldCamera(camera);
        const auto [rx, ry, rz] = right;
        const auto [ux, uy, uz] = up;
        const auto [fx, fy, fz] = forward;

        // OpenGL column-major view matrix.
        const float view[] = {
            rx, ux, -fx, 0.0f,
            ry, uy, -fy, 0.0f,
            rz, uz, -fz, 0.0f,

            -(
                rx * camera.position.x +
                ry * camera.position.y +
                rz * camera.position.z),

            -(
                ux * camera.position.x +
                uy * camera.position.y +
                uz * camera.position.z),

            fx * camera.position.x +
                fy * camera.position.y +
                fz * camera.position.z,

            1.0f};

        // --------------------------------------------------------
        // PROJECTION
        //
        // Standard OpenGL perspective projection.
        // OpenGL camera space looks toward negative Z.
        // --------------------------------------------------------

        const float nearPlane =
            camera.nearPlane;

        const float farPlane =
            camera.farPlane;

        const float projection[] = {
            horizontalScale,
            0.0f,
            0.0f,
            0.0f,

            0.0f,
            verticalScale,
            0.0f,
            0.0f,

            0.0f,
            0.0f,
            (
                farPlane +
                nearPlane) /
                (nearPlane -
                 farPlane),
            -1.0f,

            0.0f,
            0.0f,
            (
                2.0f *
                farPlane *
                nearPlane) /
                (nearPlane -
                 farPlane),
            0.0f};

        glUniformMatrix4fv(
            viewLocation_,
            1,
            GL_FALSE,
            view);

        glUniformMatrix4fv(
            projectionLocation_,
            1,
            GL_FALSE,
            projection);
    }

    void OpenGLRenderer::drawModel(
        const std::shared_ptr<const RenderModel>& model,
        const eld::math::Mat4 &modelMatrix,
        const Pose* pose)
    {
        ++stats_.objects;

        frameModels_.insert(model.get());

        stats_.uniqueModels =
            frameModels_.size();

        const GpuModel &gpuModel =
            ensureModel(model);

        const bool preview = style_ == Style::UnlitPreview;
        const auto transformMatrix = preview
            ? modelMatrix * previewView_ * previewProjection_
            : modelMatrix;
        glUniformMatrix4fv(transformLocation_, 1, GL_FALSE, &transformMatrix.m[0][0]);

        if (!preview)
        {
            glUniform1i(unlitLocation_, GL_FALSE);
        }

        for (
            std::size_t meshIndex = 0;
            meshIndex <
            model->meshes.size();
            ++meshIndex)
        {
            ++stats_.meshes;

            const RenderMesh &mesh =
                model->meshes.at(
                    meshIndex);

            const GpuMesh &gpuMesh =
                gpuModel.meshes.at(
                    meshIndex);

            bindPose(mainPose_, pose, meshIndex);

            glBindVertexArray(
                gpuMesh.vao);

            if (mesh.sections.empty())
            {
                if (preview)
                {
                    continue;
                }

                glBindTexture(
                    GL_TEXTURE_2D,
                    0);

                glUniform1i(
                    hasTextureLocation_,
                    GL_FALSE);

                glUniform1i(
                    alphaModeLocation_,
                    0);
                if (enhanced_)
                {
                    glUniform1i(waterLocation_, GL_FALSE);
                }

                glDisable(
                    GL_BLEND);

                glDepthMask(
                    GL_TRUE);

                ++stats_.drawCalls;
                stats_.triangles +=
                    static_cast<std::uint64_t>(
                        gpuMesh.indexCount
                    ) / 3u;

                ++stats_.drawTextureBinds;

                glDrawElements(
                    GL_TRIANGLES,
                    gpuMesh.indexCount,
                    GL_UNSIGNED_INT,
                    nullptr);

                continue;
            }

            for (
                const RenderMeshSection &
                    section :
                mesh.sections)
            {
                GpuTexture* gpuTexture = nullptr;
                const auto &material = model->materials[section.materialIndex];

                if (material.texture)
                {
                    gpuTexture = &ensureTexture(material.texture);
                    frameTextures_.insert(material.texture.get());
                    stats_.uniqueTextures = frameTextures_.size();
                }

                if (preview)
                {
                    const auto &color = material.baseColor;
                    glUniform4f(baseColorLocation_, color.x, color.y, color.z, color.w);
                    glUniform1f(depthBiasLocation_, section.depthBias / previewDepthRange_);
                    if (material.doubleSided)
                    {
                        glDisable(GL_CULL_FACE);
                    }
                    else
                    {
                        glEnable(GL_CULL_FACE);
                    }
                }

                ++stats_.drawTextureBinds;

                glBindTexture(
                    GL_TEXTURE_2D,
                    gpuTexture ? gpuTexture->id : 0);

                glUniform1i(
                    hasTextureLocation_,
                    gpuTexture != nullptr
                        ? GL_TRUE
                        : GL_FALSE);

                int alphaMode = 0;

                glDisable(
                    GL_BLEND);

                glDepthMask(
                    GL_TRUE);

                switch (material.alphaMode)
                {
                case AlphaMode::Masked:
                    alphaMode = 1;
                    break;

                case AlphaMode::Blended:
                    alphaMode = 2;

                    glEnable(
                        GL_BLEND);

                    break;

                case AlphaMode::Opaque:
                default:
                    alphaMode = 0;
                    break;
                }

                if (gpuTexture)
                {
                    ++stats_.samplerConfigurations;

                    const bool usePixelMipmaps = pixelMipmaps_ && material.alphaMode == AlphaMode::Opaque &&
                        material.sampler.filter == TextureFilter::Nearest;
                    if (usePixelMipmaps)
                    {
                        ensureMipmaps(*gpuTexture);
                    }
                    configureTextureSampler(material.sampler, usePixelMipmaps);
                }

                glUniform1i(
                    alphaModeLocation_,
                    alphaMode);

                if (!preview)
                {
                    glUniform1i(unlitLocation_, material.unlit);
                    if (enhanced_)
                    {
                        glUniform1i(waterLocation_, material.surface == MaterialSurface::Water);
                    }
                }

                const std::uintptr_t
                    byteOffset =
                        static_cast<
                            std::uintptr_t>(
                            section.firstIndex) *
                        sizeof(
                            std::uint32_t);

                ++stats_.sectionsDrawn;
                ++stats_.drawCalls;

                stats_.triangles +=
                    static_cast<std::uint64_t>(
                        section.indexCount
                    ) / 3u;

                glDrawElements(
                    GL_TRIANGLES,
                    static_cast<GLsizei>(
                        section.indexCount),
                    GL_UNSIGNED_INT,
                    reinterpret_cast<
                        const void *>(
                        byteOffset));
            }
        }
    }

    void OpenGLRenderer::endFrame()
    {
        if (shadowsEnabled_)
        {
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, 0);
            glActiveTexture(GL_TEXTURE0);
        }
        glBindTexture(
            GL_TEXTURE_2D,
            0);

        glBindVertexArray(
            0);

        glUseProgram(
            0);

        glPolygonMode(
            GL_FRONT_AND_BACK,
            GL_FILL);
    }

}
