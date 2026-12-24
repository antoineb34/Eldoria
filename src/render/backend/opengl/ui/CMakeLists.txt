set(imgui_backends "${PROJECT_SOURCE_DIR}/libs/imgui/backends")
add_library(eldoria_render_ui STATIC
    UI.cpp
    ${imgui_backends}/imgui_impl_opengl3.cpp
)
add_library(Eldoria::RenderUI ALIAS eldoria_render_ui)

target_include_directories(eldoria_render_ui PRIVATE ${imgui_backends})
target_link_libraries(eldoria_render_ui
    PUBLIC Eldoria::Renderer Eldoria::PlatformUI
    PRIVATE Eldoria::Render ${CMAKE_DL_LIBS}
)
