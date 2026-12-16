add_executable(eldoria_forge_animation_tests FrameEditingTests.cpp)
target_link_libraries(eldoria_forge_animation_tests PRIVATE
    Eldoria::ForgeAnimation
    Eldoria::Graphics
    Catch2::Catch2WithMain
)
include(Catch)
catch_discover_tests(eldoria_forge_animation_tests)
