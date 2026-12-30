add_library(eldoria_host STATIC Host.cpp Host.h)
add_library(Eldoria::Host ALIAS eldoria_host)

target_compile_features(eldoria_host PUBLIC cxx_std_20)
target_include_directories(eldoria_host PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(eldoria_host PUBLIC Eldoria::Platform Eldoria::Renderer)
