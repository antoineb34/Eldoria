add_library(eldoria_game STATIC
    Equipment.cpp
    Firemaking.cpp
    GameWorld.cpp
    GameplayContent.cpp
    GroundItems.cpp
    Inventory.cpp
    Melee.cpp
    Mining.cpp
    Npc.cpp
    PlayerLife.cpp
    SkillBook.cpp
    Woodcutting.cpp
)

add_library(Eldoria::Game ALIAS eldoria_game)

target_include_directories(eldoria_game PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/..
)

target_link_libraries(eldoria_game PUBLIC
    Eldoria::World
)
