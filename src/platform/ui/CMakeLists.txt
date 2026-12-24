set(imgui_dir "${PROJECT_SOURCE_DIR}/libs/imgui")
if(NOT EXISTS "${imgui_dir}/imgui.cpp")
    message(FATAL_ERROR "PlatformUI needs libs/imgui. Run git submodule update --init -- libs/imgui")
endif()

add_library(eldoria_platform_ui STATIC
    Context.cpp
    Theme.cpp
    widgets/Button.h
    widgets/TabBar.h

    ${imgui_dir}/imgui.cpp
    ${imgui_dir}/imgui_draw.cpp
    ${imgui_dir}/imgui_tables.cpp
    ${imgui_dir}/imgui_widgets.cpp
    ${imgui_dir}/backends/imgui_impl_sdl3.cpp
    ${imgui_dir}/backends/imgui_impl_opengl3.cpp
)

add_library(Eldoria::PlatformUI ALIAS eldoria_platform_ui)

target_include_directories(eldoria_platform_ui
    PUBLIC ${imgui_dir}
    PRIVATE ${imgui_dir}/backends
)

target_link_libraries(eldoria_platform_ui
    PUBLIC Eldoria::Platform
    PRIVATE OpenGL::GL ${CMAKE_DL_LIBS}
)
