find_package(nlohmann_json 3.11 REQUIRED)
add_executable(eldoria_forge_tests DefinitionForgeTests.cpp ImageForgeTests.cpp ModelForgeTests.cpp FrameEditingTests.cpp PublicationTests.cpp)
target_link_libraries(eldoria_forge_tests PRIVATE Eldoria::Forge Catch2::Catch2WithMain nlohmann_json::nlohmann_json)
eldoria_discover_tests(eldoria_forge_tests)
