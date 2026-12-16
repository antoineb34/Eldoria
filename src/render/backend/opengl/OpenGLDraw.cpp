#include "OpenGLRenderer.h"

#include <algorithm>
#include <cstdint>

#include "render/camera/CameraView.h"
#include "render/camera/Projection.h"

namespace eld::render::opengl
{

    namespace
    {
        constexpr eld::math::Vec3 AmbientLight{0.69f, 0.73f, 0.77f};
        constexpr eld::math::Vec3 SunlightColor{0.43f, 0.37f, 0.30f};

        // Muted blue-grey haze keeps distant silhouettes and the original palette legible.
        constexpr eld::math::Vec3 FogColor{0.31f, 0.40f, 0.455f};
    }

    const eld::math::Vec3 OpenGLRenderer::SunDirection =
        eld::math::Vec3{-0.52f, 0.84f, 0.33f}.normalized();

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
            setCameraView(camera);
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

    void OpenGLRenderer::setCameraView(const Camera &camera)
    {
        // --------------------------------------------------------
        // VIEW
        //
        // Client camera convention:
        // yaw = 0, pitch = 0
        //     -> look toward negative Z.
        // --------------------------------------------------------

        const auto [right, up, forward, horizontalScale, verticalScale] = buildCameraView(camera);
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
