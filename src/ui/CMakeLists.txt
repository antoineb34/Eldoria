set(imgui_dir "${PROJECT_SOURCE_DIR}/libs/imgui")

add_library(eldoria_ui STATIC
    UI.h
    UI.cpp
    Theme.h
    Theme.cpp
    widgets/Button.h
    widgets/TabBar.h
    backend/SDL3.h
    backend/SDL3.cpp
    backend/OpenGL.h
    backend/OpenGL.cpp

    "${imgui_dir}/imgui.cpp"
    "${imgui_dir}/imgui_draw.cpp"
    "${imgui_dir}/imgui_tables.cpp"
    "${imgui_dir}/imgui_widgets.cpp"
    "${imgui_dir}/backends/imgui_impl_sdl3.cpp"
    "${imgui_dir}/backends/imgui_impl_opengl3.cpp"
)

add_library(Eldoria::UI ALIAS eldoria_ui)
target_compile_features(eldoria_ui PUBLIC cxx_std_20)
target_include_directories(eldoria_ui
    PUBLIC "${PROJECT_SOURCE_DIR}/src" "${imgui_dir}"
    PRIVATE "${imgui_dir}/backends"
)
target_link_libraries(eldoria_ui
    PRIVATE Eldoria::Platform Eldoria::Renderer OpenGL::GL ${CMAKE_DL_LIBS}
)
