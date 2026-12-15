add_executable(eldoria_spatial_tests
    SpatialConventionTests.cpp
    ScenePickingTests.cpp
    TerrainCodecTests.cpp
    TerrainAuthoringTests.cpp
    PlacementEditorTests.cpp
    ClassicMinimapMapTests.cpp
    ../../src/apps/elclient/PlayerController.cpp
)

target_include_directories(eldoria_spatial_tests PRIVATE
    ../../src/apps/elclient
)

target_link_libraries(eldoria_spatial_tests PRIVATE
    Eldoria::Assets
    Eldoria::Graphics
    Eldoria::Protocol
    Eldoria::MapRuntime
    Catch2::Catch2WithMain
)

include(Catch)
catch_discover_tests(eldoria_spatial_tests)
