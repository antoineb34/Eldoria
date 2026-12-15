add_library(eldoria_graphics STATIC
    animation/AnimationPlayer.cpp
    animation/ModelSkinGroups.cpp
    animation/ModelAnimator.cpp
    region/RegionBuilder.cpp

    gltf/GltfReader.cpp
    gltf/GltfReadError.cpp
    ${PROJECT_SOURCE_DIR}/libs/yyjson/yyjson.c

    map/TerrainBuilder.cpp
    map/TerrainPicker.cpp
    map/ScenePicker.cpp
    map/ClassicTerrainLighting.cpp
    map/ClassicTerrainAppearance.cpp
    map/ClassicTerrainShape.cpp
    map/ClassicMinimapMap.cpp
    map/LocationBuilder.cpp
    map/LocationBatchBuilder.cpp
    map/LocationModelBuilder.cpp
    map/DeduplicateVertices.cpp

    model/InventoryModel.cpp
    model/ModelCompiler.cpp
    model/ModelCompileError.cpp
    model/ModelBuilder.cpp
    model/ModelLibrary.cpp
    model/NpcModel.cpp
    model/WoodcuttingPresentation.cpp

    texture/TextureBuilder.cpp
    texture/TextureLibrary.cpp
)

add_library(
    Eldoria::Graphics
    ALIAS eldoria_graphics
)

target_include_directories(
    eldoria_graphics
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_include_directories(eldoria_graphics SYSTEM
    PUBLIC ${PROJECT_SOURCE_DIR}/libs/cgltf
    PRIVATE ${PROJECT_SOURCE_DIR}/libs/yyjson
)
target_link_libraries(
    eldoria_graphics
    PUBLIC
        Eldoria::World
        Eldoria::Assets
        Eldoria::Render
)
