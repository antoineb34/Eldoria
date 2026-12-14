find_package(OpenSSL REQUIRED COMPONENTS Crypto)

add_library(eldoria_runtime_map STATIC
    PlacementEditor.cpp
    PlacementRevisions.cpp
    TerrainStrokeGesture.cpp
    RegionBuilder.cpp
    RegionProvider.cpp
    WorldStreamer.cpp
)

add_library(
    Eldoria::MapRuntime
    ALIAS eldoria_runtime_map
)

target_include_directories(
    eldoria_runtime_map
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)

target_link_libraries(
    eldoria_runtime_map
    PUBLIC
        Eldoria::Assets
        Eldoria::World
    PRIVATE
        OpenSSL::Crypto
        ZLIB::ZLIB
)

# World provides the production brush backend when its contract branch lands.
# The editor and its transaction tests build independently of that checkout.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/TerrainAuthoring.cpp")
    target_sources(eldoria_runtime_map PRIVATE TerrainAuthoring.cpp)
    target_compile_definitions(eldoria_runtime_map PUBLIC ELDORIA_HAS_TERRAIN_AUTHORING)
endif()
