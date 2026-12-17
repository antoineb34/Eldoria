add_executable(eldoria_spatial_tests
    SpatialConventionTests.cpp
    ScenePickingTests.cpp
    NativeMapCodecTests.cpp
    RegionCorpusTests.cpp
    TerrainCodecTests.cpp
    TerrainAuthoringTests.cpp
    PlacementEditorTests.cpp
    ClassicMinimapMapTests.cpp
    ../../src/apps/elclient/PlayerController.cpp
    ../../src/apps/elforge/authoring/terrain/TerrainStrokeGesture.cpp
)

target_include_directories(eldoria_spatial_tests PRIVATE
    ../../src/apps/elforge/authoring/terrain
    ../../src/apps/elclient
)

target_link_libraries(eldoria_spatial_tests PRIVATE
    Eldoria::Assets
    Eldoria::Graphics
    Eldoria::Protocol
    Eldoria::Forge
    Catch2::Catch2WithMain
)

eldoria_discover_tests(eldoria_spatial_tests)

if(ELDORIA_CONSOLIDATION_REVIEW)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_executable(eldoria_review_cache_bridge ../../tools/asset_pipeline/cache_bridge.cpp)
    target_link_libraries(eldoria_review_cache_bridge PRIVATE Eldoria::Forge)
    add_test(NAME "Static scenery registration checks"
        COMMAND "${Python3_EXECUTABLE}" -B -m unittest discover
            -s "${CMAKE_SOURCE_DIR}/tools/asset_pipeline/tests" -p test_registration.py)
    eldoria_label_test("Static scenery registration checks")
endif()
