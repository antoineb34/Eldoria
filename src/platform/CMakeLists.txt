add_library(eldoria_platform STATIC
    Event.cpp
    Window.cpp
    Input.cpp
    InputControls.cpp
)

add_library(Eldoria::Platform ALIAS eldoria_platform)

target_include_directories(eldoria_platform PUBLIC
    ${PROJECT_SOURCE_DIR}/src
)

target_link_libraries(eldoria_platform PUBLIC SDL3::SDL3)
target_compile_features(eldoria_platform PUBLIC cxx_std_20)

# Standalone checks for the desktop build, independent of the legacy test suite.
if(ELDORIA_BUILD_EDITOR OR ELDORIA_BUILD_CLIENT)
    add_executable(eldoria_input_tests EXCLUDE_FROM_ALL
        ${PROJECT_SOURCE_DIR}/tests/platform/InputTests.cpp)
    target_link_libraries(eldoria_input_tests PRIVATE Eldoria::Platform)
    target_compile_features(eldoria_input_tests PRIVATE cxx_std_20)
    add_custom_target(eldoria_check_input
        COMMAND eldoria_input_tests DEPENDS eldoria_input_tests VERBATIM)
endif()
