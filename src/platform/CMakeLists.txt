add_library(eldoria_platform STATIC
    Window.cpp
    Input.cpp
)

add_library(Eldoria::Platform ALIAS eldoria_platform)

target_include_directories(eldoria_platform PUBLIC
    ${PROJECT_SOURCE_DIR}/src
)

target_link_libraries(eldoria_platform
    PUBLIC SDL3::SDL3
    PRIVATE eldoria_glad
)

# A window-only build has no dependency on the ImGui submodule.
if(ELDORIA_BUILD_EDITOR OR EXISTS "${PROJECT_SOURCE_DIR}/libs/imgui/imgui.cpp")
    add_subdirectory(ui EXCLUDE_FROM_ALL)
endif()
