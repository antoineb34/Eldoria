#include "OpenGLRenderer.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

#include "host/sdl/SdlOpenGLContext.h"
#include "render/camera/CameraView.h"
#include "render/scene/Pose.h"

namespace eld::render::opengl
{

    namespace
    {
        bool outsideCameraFrustum(const ModelBounds& bounds, const eld::math::Mat4& modelMatrix,
                                  const Camera& camera, const CameraView& view)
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
    }

    OpenGLRenderer::OpenGLRenderer(Style style)
        : style_(style),
          context_(SDL_GL_GetCurrentContext())
    {
        if (context_ == nullptr)
        {
            throw std::runtime_error("OpenGLRenderer requires a current OpenGL context");
        }

        if (!host::ensureOpenGLLoaded())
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

        initializeProgram();

        if (style_ == Style::UnlitPreview)
        {
            glCullFace(GL_BACK);
            glFrontFace(GL_CCW);
        }

        glBlendFunc(
            GL_SRC_ALPHA,
            GL_ONE_MINUS_SRC_ALPHA);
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

    OpenGLRenderer::FrameStats OpenGLRenderer::render(
        const RenderScene &submitted,
        const FrameOptions &options)
    {
        if (SDL_GL_GetCurrentContext() != context_)
        {
            throw std::runtime_error("OpenGLRenderer called without its context current");
        }

        if ((options.diagnostic == DiagnosticPass::Identifiers) != (options.identification != nullptr)) {
            throw std::invalid_argument("Identifiers require an output range map");
        }
        if (options.identification) options.identification->clear();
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
        // ImGui and other views can change context state between frames.
        // Establish it before the shadow pass as well as the main pass.
        const GLenum sceneDepthFunc = style_ == Style::UnlitPreview ? GL_LEQUAL : GL_LESS;
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(sceneDepthFunc);
        glDepthMask(GL_TRUE);
        glDisable(GL_SCISSOR_TEST);
        if (style_ == Style::LitWorld)
            glDisable(GL_CULL_FACE);

        if (hasPoses) {
            uploadPosePalettes(scene);
        }

        const auto* environment = style_ == Style::LitWorld && scene.environment
            ? &*scene.environment : nullptr;
        shadowsEnabled_ = environment && environment->shadows && options.polygonMode == PolygonMode::Fill &&
                          options.diagnostic == DiagnosticPass::Color;
        if (shadowsEnabled_)
        {
            renderShadowMap(scene, environment->sunlightDirection);
        }

        const bool identifying = options.identification != nullptr;
        const bool restoreDithering = identifying && glIsEnabled(GL_DITHER);
        const bool restoreSrgb = identifying && glIsEnabled(GL_FRAMEBUFFER_SRGB);
        if (restoreDithering) glDisable(GL_DITHER);
        if (restoreSrgb) glDisable(GL_FRAMEBUFFER_SRGB);
        const auto finishFrame = [&] {
            endFrame();
            if (restoreDithering) glEnable(GL_DITHER);
            if (restoreSrgb) glEnable(GL_FRAMEBUFFER_SRGB);
        };
        beginFrame(scene.camera, environment, options);
        currentPoseMode_ = 0;
        glUniform1i(mainPose_.mode, 0);
        const auto view = style_ == Style::LitWorld
            ? std::optional{buildCameraView(scene.camera)} : std::nullopt;

        bool drawingOverlays = false;
        try
        {
            const auto drawObject = [&](const RenderObject& object, std::size_t index) {
                if (const auto& model = object.model) {
                    const auto matrix = buildModelMatrix(object.transform);
                    const auto& bounds = object.pose ? object.pose->bounds() : model->bounds;
                    if (view && bounds && outsideCameraFrustum(*bounds, matrix, scene.camera, *view)) {
                        return;
                    }
                    drawModel(model, matrix, object.pose.get(), index, options);
                } else {
                    ++stats_.staleModels;
                }
            };
            bool hasOverlays = false;
            for (std::size_t index = 0; index < scene.objects.size(); ++index) {
                const auto& object = scene.objects[index];
                if (!object.visible) {
                    continue;
                }
                if (object.overlay) {
                    hasOverlays = true;
                } else {
                    drawObject(object, index);
                }
            }
            if (hasOverlays) {
                drawingOverlays = true;
                glDepthFunc(GL_LEQUAL);
                for (std::size_t index = 0; index < scene.objects.size(); ++index) {
                    const auto& object = scene.objects[index];
                    if (object.visible && object.overlay) {
                        drawObject(object, index);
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
            finishFrame();
            throw;
        }

        finishFrame();
        return stats_;
    }
}
