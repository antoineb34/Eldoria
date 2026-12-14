add_library(eldoria_server STATIC
    app/ServerRunLoop.cpp
    session/Session.cpp
    session/GameplayIngress.cpp
    app/GameplayGateway.cpp
)

target_include_directories(eldoria_server PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(eldoria_server PUBLIC
    Eldoria::Network
    Eldoria::Game
)

add_executable(elserver
    main.cpp
    app/ElServerApp.cpp
    app/MultiplayerDemo.cpp
)

target_link_libraries(elserver PRIVATE
    eldoria_server
    Eldoria::Assets
    Eldoria::MapRuntime
)
