find_package(nlohmann_json 3.11 REQUIRED)
find_package(OpenSSL REQUIRED COMPONENTS Crypto)

add_library(eldoria_forge STATIC
    animation/FrameEditing.cpp
    animation/ModelAnimationEditing.cpp
    animation/FrameSession.cpp
    capture/CaptureRevision.cpp
    capture/DraftCheckpoint.cpp
    capture/ImageComparison.cpp
    capture/SceneCapture.cpp
    capture/WorldDiagnostics.cpp
    command/CommandExecutor.cpp
    command/CommandReader.cpp
    command/CommandWriter.cpp
    definition/DefinitionFields.cpp
    definition/DefinitionReferences.cpp
    definition/DefinitionSession.cpp
    image/ImageAnalysis.cpp
    image/ImageOperation.cpp
    image/ImagePreview.cpp
    image/ImageSelection.cpp
    image/ImageSession.cpp
    inspection/AssetInspection.cpp
    inspection/WorldInspection.cpp
    world/WorldSession.cpp
    world/WorldCommands.cpp
    world/WorldRecipe.cpp
    world/region/WorldRevisions.cpp
    world/terrain/TerrainEditing.cpp
    model/ModelSession.cpp
    model/boolean/Boolean.cpp
    model/deform/Deform.cpp
    model/material/Material.cpp
    model/mesh/Mesh.cpp
    model/primitive/Primitive.cpp
    model/selection/Selection.cpp
    model/topology/Topology.cpp
    model/transform/Transform.cpp
    model/uv/Uv.cpp
)
add_library(Eldoria::Forge ALIAS eldoria_forge)
target_include_directories(eldoria_forge PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(eldoria_forge PUBLIC Eldoria::Assets Eldoria::Graphics Eldoria::Render
    PRIVATE nlohmann_json::nlohmann_json OpenSSL::Crypto ZLIB::ZLIB)
