add_executable(eldoria_asset_tests
    DefinitionIndexTests.cpp
    DefinitionWriterTests.cpp
    LocationDefinitionTests.cpp
    LocationEncoderTests.cpp
    RegionStoreTests.cpp
)

target_link_libraries(eldoria_asset_tests PRIVATE
    Eldoria::Assets
    Catch2::Catch2WithMain
)

include(Catch)
catch_discover_tests(eldoria_asset_tests)
