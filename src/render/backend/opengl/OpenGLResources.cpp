#include "OpenGLRenderer.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace eld::render::opengl
{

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
}
