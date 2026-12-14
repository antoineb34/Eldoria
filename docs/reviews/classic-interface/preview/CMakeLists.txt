cmake_minimum_required(VERSION 3.20)
project(EldoriaInterfaceReview LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

get_filename_component(eldoria_root "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)
add_subdirectory("${eldoria_root}" eldoria EXCLUDE_FROM_ALL)

# Reuse the committed client sources with the review fixture as the sole entry point.
get_target_property(client_sources elclient SOURCES)
get_target_property(client_directory elclient SOURCE_DIR)
get_target_property(client_libraries elclient LINK_LIBRARIES)
list(REMOVE_ITEM client_sources main.cpp)
list(TRANSFORM client_sources PREPEND "${client_directory}/")
add_executable(eldoria_interface_review main.cpp ${client_sources})
target_include_directories(eldoria_interface_review PRIVATE "${client_directory}")
target_link_libraries(eldoria_interface_review PRIVATE ${client_libraries})
set_target_properties(eldoria_interface_review PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
