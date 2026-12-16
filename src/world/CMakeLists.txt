add_library(eldoria_world STATIC
    location/LocationLoader.cpp
    region/Region.cpp
    region/RegionLoader.cpp
    region/Terrain.cpp
    collision/Pathfinder.cpp
    World.cpp
    WorldStreamer.cpp
)

add_library(
    Eldoria::World
    ALIAS eldoria_world
)

# Expose src/ so consumers can write:
#
#   #include "world/region/Region.h"
#
target_include_directories(
    eldoria_world
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/..
)

target_link_libraries(eldoria_world PUBLIC Eldoria::Assets)
