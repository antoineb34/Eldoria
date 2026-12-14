add_executable(eldoria_render_resource_tests RenderResourceTests.cpp)
target_link_libraries(eldoria_render_resource_tests PRIVATE
    Eldoria::Render
    Catch2::Catch2WithMain
)

include(Catch)
catch_discover_tests(eldoria_render_resource_tests)
