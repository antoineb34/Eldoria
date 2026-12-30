#include "OpenGLRenderer.h"

#include <algorithm>
#include <cstdint>
#include <stdexcept>

#include "render/camera/CameraView.h"
#include "render/camera/Projection.h"

namespace eld::render::opengl
{

    void OpenGLRenderer::configureTextureSampler(const Sampler &sampler, bool pixelMipmaps)
    {
        const GLint filter = sampler.filter == TextureFilter::Linear ? GL_LINEAR : GL_NEAREST;
        const GLint wrapU = sampler.addressU == TextureAddressMode::Clamp ? GL_CLAMP_TO_EDGE : GL_REPEAT;
        const GLint wrapV = sampler.addressV == TextureAddressMode::Clamp ? GL_CLAMP_TO_EDGE : GL_REPEAT;
        const bool linearMin =
            sampler.minificationFilter() == TextureFilter::Linear;

        GLint minFilter = linearMin ? GL_LINEAR : GL_NEAREST;

        switch (sampler.mipmap) {
        case MipmapFilter::Nearest:
            minFilter = linearMin
                ? GL_LINEAR_MIPMAP_NEAREST
                : GL_NEAREST_MIPMAP_NEAREST;
            break;
        case MipmapFilter::Linear:
            minFilter = linearMin
                ? GL_LINEAR_MIPMAP_LINEAR
                : GL_NEAREST_MIPMAP_LINEAR;
            break;
        case MipmapFilter::None:
            if (pixelMipmaps && !linearMin) {
                minFilter = GL_NEAREST_MIPMAP_LINEAR;
            }
            break;
        }

        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, minFilter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrapU);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrapV);
    }

    void OpenGLRenderer::beginFrame(
        const Camera &camera, Viewport viewport,
        const Environment* environment,
        const FrameOptions &options)
    {
        glCullFace(GL_BACK);
        glFrontFace(GL_CCW);
        glViewport(
            0,
            0,
            static_cast<GLsizei>(
                viewport.width),
            static_cast<GLsizei>(
                viewport.height));

        environmentEnabled_ = environment != nullptr;
        pixelMipmaps_ = environment && environment->pixelMipmaps;
        auto color = options.diagnostic == DiagnosticPass::Identifiers
            ? eld::math::Vec4{0,0,0,1} : options.clearColor;
        glClearColor(color.x, color.y, color.z, color.w);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        glUseProgram(program_);
        glUniform1i(diagnosticLocation_, static_cast<GLint>(options.diagnostic));

        if (style_ == Style::UnlitPreview)
        {
            previewView_ = buildViewMatrix(camera);
            previewProjection_ = buildProjectionMatrix(camera, viewport);
            previewDepthRange_ = std::max(camera.farPlane - camera.nearPlane, 1.0f);
        }
        else
        {
            setCameraView(camera, viewport);
            glUniform1i(environmentEnabledLocation_, environmentEnabled_);
            glUniform1i(shadowsEnabledLocation_, shadowsEnabled_);
            glUniform1i(shadowSamplerLocation_, 1);
            if (shadowsEnabled_)
            {
                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, shadowTexture_);
                glUniformMatrix4fv(shadowMatrixLocation_, 1, GL_FALSE, &shadowViewProjection_.m[0][0]);
            }
            if (environment)
            {
                const auto& sun = environment->sunlightDirection;
                const auto& ambient = environment->ambientLight;
                const auto& light = environment->sunlightColor;
                const auto& fog = environment->fogColor;
                glUniform3f(sunlightLocation_, sun.x, sun.y, sun.z);
                glUniform3f(ambientLightLocation_, ambient.x, ambient.y, ambient.z);
                glUniform3f(sunlightColorLocation_, light.x, light.y, light.z);
                glUniform3f(cameraPositionLocation_, camera.position.x, camera.position.y, camera.position.z);
                glUniform3f(fogColorLocation_, fog.x, fog.y, fog.z);
                glUniform1f(waterTimeLocation_, environment->waterTimeSeconds);
            }
        }

        glActiveTexture(GL_TEXTURE0);
        glUniform1i(textureLocation_, 0);
        glPolygonMode(
            GL_FRONT_AND_BACK,
            options.polygonMode == PolygonMode::Wireframe ? GL_LINE : GL_FILL);
    }

    void OpenGLRenderer::setCameraView(const Camera &camera, Viewport viewport)
    {
        // --------------------------------------------------------
        // VIEW
        //
        // Client camera convention:
        // yaw = 0, pitch = 0
        //     -> look toward negative Z.
        // --------------------------------------------------------

        const auto [right, up, forward, horizontalScale, verticalScale] = buildCameraView(camera, viewport);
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
        const std::shared_ptr<const Model>& model,
        const eld::math::Mat4 &modelMatrix,
        const Pose* pose,
        std::size_t objectIndex,
        RenderPass pass, bool continuation,
        const FrameOptions& options)
    {
        const auto registerRange = [&](std::size_t mesh, std::optional<std::uint32_t> material,
                                       std::uint32_t firstIndex, std::uint32_t indexCount) {
            if (!options.identification || indexCount == 0) return;
            auto& ranges = *options.identification;
            const auto firstId = ranges.empty() ? 1u : ranges.back().firstId + ranges.back().triangleCount;
            const auto count = indexCount / 3;
            if (firstId + count - 1 > 0xffffffu) {
                throw std::invalid_argument("Identification pass exceeds its 24-bit triangle limit");
            }
            ranges.push_back({firstId, objectIndex, mesh, material, firstIndex, count});
            glUniform1ui(identifierBaseLocation_, firstId);
        };
        if (!continuation) ++stats_.objects;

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
        if (preview && options.diagnostic == DiagnosticPass::Normals) {
            glUniformMatrix4fv(diagnosticNormalMatrixLocation_, 1, GL_FALSE, &modelMatrix.m[0][0]);
        }

        if (!preview)
        {
            glUniform1i(unlitLocation_, options.unlit);
        }

        for (
            std::size_t meshIndex = 0;
            meshIndex <
            model->meshes.size();
            ++meshIndex)
        {
            if (!continuation) ++stats_.meshes;

            const Mesh &mesh =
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
                if (preview || pass == RenderPass::Transparent)
                {
                    continue;
                }

                if (options.backfaceCulling)
                    glEnable(GL_CULL_FACE);
                else
                    glDisable(GL_CULL_FACE);
                glUniform4f(baseColorLocation_, 1, 1, 1, 1);
                glUniform1i(unlitLocation_, options.unlit);
                glBindTexture(
                    GL_TEXTURE_2D,
                    0);

                glUniform1i(
                    hasTextureLocation_,
                    GL_FALSE);

                glUniform1i(
                    alphaModeLocation_,
                    0);
                if (environmentEnabled_)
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

                registerRange(meshIndex, std::nullopt, 0, gpuMesh.indexCount);
                glDrawElements(
                    GL_TRIANGLES,
                    gpuMesh.indexCount,
                    GL_UNSIGNED_INT,
                    nullptr);

                continue;
            }

            for (
                const MeshSection &
                    section :
                mesh.sections)
            {
                GpuTexture* gpuTexture = nullptr;
                const auto &material = model->materials[section.materialIndex];
                if (!acceptsMaterial(pass, material.alphaMode)) continue;

                if (options.textures && material.texture)
                {
                    gpuTexture = &ensureTexture(material.texture);
                    frameTextures_.insert(material.texture.get());
                    stats_.uniqueTextures = frameTextures_.size();
                }

                const auto& color = material.baseColor;
                glUniform4f(baseColorLocation_, color.x, color.y, color.z, color.w);
                if ((preview || options.backfaceCulling) && !material.doubleSided)
                    glEnable(GL_CULL_FACE);
                else
                    glDisable(GL_CULL_FACE);
                if (preview)
                    glUniform1f(depthBiasLocation_, section.depthBias / previewDepthRange_);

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

                    if (options.diagnostic == DiagnosticPass::Color) glEnable(GL_BLEND);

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
                        material.sampler.filter == TextureFilter::Nearest &&
                        material.sampler.minificationFilter() == TextureFilter::Nearest;
                    if (usePixelMipmaps || material.sampler.mipmap != MipmapFilter::None)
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
                    glUniform1i(unlitLocation_, options.unlit || material.unlit);
                    if (environmentEnabled_)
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

                registerRange(meshIndex, section.materialIndex, section.firstIndex, section.indexCount);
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
