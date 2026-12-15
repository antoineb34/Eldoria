add_executable(eldoria_spatial_tests
    SpatialConventionTests.cpp
    ScenePickingTests.cpp
    NativeMapCodecTests.cpp
    RegionRegistrationTests.cpp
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

option(ELDORIA_CONSOLIDATION_REVIEW "Enable private consolidation review tools" OFF)
if(ELDORIA_CONSOLIDATION_REVIEW)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_executable(eldoria_review_cache_bridge ../../tools/asset_pipeline/cache_bridge.cpp)
    target_link_libraries(eldoria_review_cache_bridge PRIVATE Eldoria::MapRuntime ZLIB::ZLIB)
    add_test(NAME "Static scenery registration checks"
        COMMAND "${Python3_EXECUTABLE}" -B -m unittest discover
            -s "${CMAKE_SOURCE_DIR}/tools/asset_pipeline/tests" -p "test_*.py")
    set_tests_properties("Static scenery registration checks" PROPERTIES
        ENVIRONMENT "ELDORIA_SCENERY_BRIDGE=$<TARGET_FILE:eldoria_review_cache_bridge>")
endif()
