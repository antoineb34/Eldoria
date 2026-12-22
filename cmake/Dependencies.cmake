include(FetchContent)

find_package(ZLIB REQUIRED)
find_package(BZip2 REQUIRED)

if(ELDORIA_BUILD_CLIENT OR ELDORIA_BUILD_EDITOR OR ELDORIA_BUILD_SERVER OR BUILD_TESTING)
    find_package(Threads REQUIRED)
endif()

if(ELDORIA_BUILD_CLIENT OR ELDORIA_BUILD_EDITOR OR ELDORIA_BUILD_SERVER)
    # Asio is header-only here. Skip the dependency's own project.
    FetchContent_Declare(asio
        GIT_REPOSITORY https://github.com/chriskohlhoff/asio.git
        GIT_TAG asio-1-38-2
        SOURCE_SUBDIR .eldoria-no-cmake
    )
    FetchContent_MakeAvailable(asio)
    add_library(eldoria_asio INTERFACE)
    add_library(Eldoria::Asio ALIAS eldoria_asio)
    target_include_directories(eldoria_asio SYSTEM INTERFACE "${asio_SOURCE_DIR}/asio/include")
    target_compile_definitions(eldoria_asio INTERFACE ASIO_STANDALONE ASIO_NO_DEPRECATED)
    target_link_libraries(eldoria_asio INTERFACE Threads::Threads)
endif()

if(eldoria_graphical OR ELDORIA_BUILD_SERVER)
    set(BUILD_MIDILIBRARY_ONLY ON CACHE BOOL "Build only the MidiFile library" FORCE)
    FetchContent_Declare(midifile
        GIT_REPOSITORY https://github.com/craigsapp/midifile.git
        GIT_TAG 98917df5b1bf0d6e8d4c0e5fff86d6b05343e793
    )
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
    FetchContent_MakeAvailable(midifile)
endif()

if(eldoria_graphical)
    find_package(SDL3 REQUIRED CONFIG)
    find_package(OpenGL REQUIRED)
    if(NOT EXISTS "${PROJECT_SOURCE_DIR}/libs/imgui/imgui.cpp")
        message(FATAL_ERROR "Graphical targets require libs/imgui. Initialize the ImGui submodule.")
    endif()
    FetchContent_Declare(glad
        GIT_REPOSITORY https://github.com/Dav1dde/glad.git
        GIT_TAG v2.0.8
        SOURCE_SUBDIR cmake
    )
    FetchContent_MakeAvailable(glad)
    glad_add_library(eldoria_glad STATIC REPRODUCIBLE API gl:core=3.3)
endif()
