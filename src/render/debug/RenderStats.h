#pragma once

#include <cstddef>
#include <cstdint>

namespace eld::render {

struct RenderStats {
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

}
