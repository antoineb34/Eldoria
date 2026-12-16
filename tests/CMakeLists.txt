include(FetchContent)

FetchContent_Declare(
    Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG v3.15.0
    GIT_SHALLOW TRUE
)

FetchContent_MakeAvailable(Catch2)

list(APPEND CMAKE_MODULE_PATH
    ${catch2_SOURCE_DIR}/extras
)

add_subdirectory(assets)
add_subdirectory(runtime)
add_subdirectory(binary)
add_subdirectory(storage/archive)
add_subdirectory(storage/cache)
add_subdirectory(render)

add_subdirectory(spatial)
add_subdirectory(gameplay-network)

add_subdirectory(forge)
