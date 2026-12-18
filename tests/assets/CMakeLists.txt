add_executable(eldoria_asset_tests
    AnimationDefinitionCodecTests.cpp
    AssetsTests.cpp
    AssetRelationshipTests.cpp
    DefinitionCodecTests.cpp
    DefinitionIndexTests.cpp
    DefinitionWriterTests.cpp
    FloorAuthoringTests.cpp
    FrameTests.cpp
    LocationDefinitionTests.cpp
    LocationEncoderTests.cpp
    ModelEncoderTests.cpp
    IndexedImageTests.cpp
    LegacyMediaStoreTests.cpp
    RegionStoreTests.cpp
    TextureStoreTests.cpp
)

target_link_libraries(eldoria_asset_tests PRIVATE
    Eldoria::Assets
    Eldoria::Graphics
    ZLIB::ZLIB
    Catch2::Catch2WithMain
)

eldoria_discover_tests(eldoria_asset_tests)

add_test(NAME "Asset Stores have no world, graphics or render dependencies"
    COMMAND ${CMAKE_COMMAND}
        "-DASSET_SOURCE_DIR=${PROJECT_SOURCE_DIR}/src/assets"
        "-DASSET_LINK_LIBRARIES=$<TARGET_PROPERTY:eldoria_assets,LINK_LIBRARIES>"
        "-DASSET_INCLUDE_DIRECTORIES=$<TARGET_PROPERTY:eldoria_assets,INCLUDE_DIRECTORIES>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/CheckAssetDependencies.cmake"
)

eldoria_label_test("Asset Stores have no world, graphics or render dependencies")
