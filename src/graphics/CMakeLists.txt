find_path(WEBP_INCLUDE_DIR NAMES webp/decode.h REQUIRED)
find_library(WEBP_LIBRARY NAMES webp REQUIRED)

add_library(eldoria_spng STATIC ../../libs/spng/spng.c)
target_compile_definitions(eldoria_spng PUBLIC SPNG_STATIC)
target_include_directories(eldoria_spng SYSTEM PUBLIC ../../libs/spng)
target_link_libraries(eldoria_spng PRIVATE ZLIB::ZLIB)

add_library(eldoria_graphics STATIC
    animation/AnimationBuilder.cpp
    animation/AnimationCompiler.cpp
    animation/AnimationLibrary.cpp
    animation/AnimationPlayer.cpp
    interface/WidgetAssembler.cpp
    animation/ModelSkinGroups.cpp
    animation/ModelAnimator.cpp
    animation/ModelAnimatorPose.cpp
    region/RegionBuilder.cpp

    region/terrain/TerrainBuilder.cpp
    region/picking/TerrainPicker.cpp
    region/terrain/TerrainLighting.cpp
    region/terrain/TerrainShape.cpp
    minimap/MinimapBuilder.cpp
    region/location/LocationBuilder.cpp
    region/location/LocationBatchBuilder.cpp
    region/DeduplicateStaticVertices.cpp

    appearance/ModelAssembly.cpp
    appearance/ItemAppearanceBuilder.cpp
    appearance/PlayerAppearanceBuilder.cpp
    appearance/NpcAppearanceBuilder.cpp
    appearance/LocationAppearanceBuilder.cpp
    model/ModelBuilder.cpp
    model/ModelCompileError.cpp
    model/ModelCompiler.cpp
    model/ModelAttributes.cpp
    model/document/ModelDocument.cpp
    model/ModelDocumentBuilder.cpp
    model/ModelBuilderDocument.cpp
    model/format/ObjReader.cpp
    model/format/GlbReader.cpp
    model/format/ObjWriter.cpp
    ${PROJECT_SOURCE_DIR}/libs/yyjson/yyjson.c
    model/ModelLibrary.cpp

    image/ImageBuilder.cpp
    image/ImageCompiler.cpp
    image/JpegReader.cpp
    image/PngReader.cpp
    image/PngWriter.cpp
    image/WebpReader.cpp

    sprite/SpriteBuilder.cpp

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

target_include_directories(eldoria_graphics SYSTEM PRIVATE
    ${WEBP_INCLUDE_DIR}
    ${PROJECT_SOURCE_DIR}/libs/cgltf
    ${PROJECT_SOURCE_DIR}/libs/yyjson
)
target_link_libraries(
    eldoria_graphics
    PUBLIC
        Eldoria::World
        Eldoria::Assets
        Eldoria::RenderCore
    PRIVATE
        eldoria_spng
        ${WEBP_LIBRARY}
)
