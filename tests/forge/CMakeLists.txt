add_executable(eldoria_forge_tests DefinitionForgeTests.cpp ImageForgeTests.cpp ModelForgeTests.cpp)
target_link_libraries(eldoria_forge_tests PRIVATE Eldoria::Forge Catch2::Catch2WithMain)
include(Catch)
catch_discover_tests(eldoria_forge_tests)
