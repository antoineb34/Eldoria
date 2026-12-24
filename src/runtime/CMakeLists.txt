add_library(eldoria_runtime STATIC
    Runtime.cpp
    scene/WorldScene.cpp
    camera/OrbitCamera.cpp
)

add_library(Eldoria::Runtime ALIAS eldoria_runtime)

target_include_directories(eldoria_runtime PUBLIC
    ${PROJECT_SOURCE_DIR}/src
)

target_link_libraries(eldoria_runtime PUBLIC
    Eldoria::Platform
    Eldoria::Renderer
    Eldoria::Assets
    Eldoria::World
    Eldoria::Graphics
)

if(ELDORIA_BUILD_CLIENT)
    add_library(eldoria_runtime_network STATIC
        session/NetworkSession.cpp
    )

    add_library(Eldoria::RuntimeNetwork ALIAS eldoria_runtime_network)

    target_include_directories(eldoria_runtime_network PUBLIC
        ${PROJECT_SOURCE_DIR}/src
    )

    target_link_libraries(eldoria_runtime_network PUBLIC
        Eldoria::Network
    )
endif()

if(ELDORIA_BUILD_EDITOR)
    add_library(eldoria_runtime_offline STATIC
        session/OfflineSession.cpp
    )

    add_library(Eldoria::RuntimeOffline ALIAS eldoria_runtime_offline)

    target_include_directories(eldoria_runtime_offline PUBLIC
        ${PROJECT_SOURCE_DIR}/src
    )
endif()
