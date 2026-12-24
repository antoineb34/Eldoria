#include "OpenGLRenderer.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

#include "Context.h"
#include "render/camera/Frustum.h"
#include "render/pipeline/RenderQueue.h"
#include "render/model/Pose.h"

namespace eld::render::opengl
{

    OpenGLRenderer::OpenGLRenderer(Style style)
        : style_(style),
          context_(SDL_GL_GetCurrentContext())
    {
        if (context_ == nullptr)
        {
            throw std::runtime_error("OpenGLRenderer requires a current OpenGL context");
        }

        if (!Context::ensureLoaded())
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

    void OpenGLRenderer::draw(const Scene& scene)
    {
        render(scene, {.clearColor = scene.clearColor});
    }

    RenderStats OpenGLRenderer::render(
        const Scene &submitted,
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

        std::optional<Scene> fallback;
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
            const RenderQueue queue(scene, style_ == Style::UnlitPreview);
            for (const auto& item : queue.items) {
                if (item.pass == RenderPass::Overlay && !drawingOverlays) {
                    drawingOverlays = true;
                    glDepthFunc(GL_LEQUAL);
                }
                const auto& object = scene.objects[item.index];
                if (const auto& model = object.model) {
                    const auto matrix = buildModelMatrix(object.transform);
                    const auto& bounds = object.pose ? object.pose->bounds() : model->bounds;
                    if (view && bounds && outsideCameraFrustum(*bounds, matrix, scene.camera, *view)) {
                        continue;
                    }
                    drawModel(model, matrix, object.pose.get(), item.index, item.pass, item.continuation, options);
                } else {
                    ++stats_.staleModels;
                }
            }
            if (drawingOverlays) glDepthFunc(sceneDepthFunc);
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
