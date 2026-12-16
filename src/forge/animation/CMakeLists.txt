add_library(eldoria_forge_animation STATIC FrameEditing.cpp FrameSession.cpp)
add_library(Eldoria::ForgeAnimation ALIAS eldoria_forge_animation)
target_include_directories(eldoria_forge_animation PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(eldoria_forge_animation PUBLIC Eldoria::Assets)
