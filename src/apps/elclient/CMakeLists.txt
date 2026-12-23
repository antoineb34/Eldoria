add_library(eldoria_client_runtime STATIC
    Client.cpp
    app/ClientOptions.cpp
    network/NetworkSession.cpp
)

target_include_directories(eldoria_client_runtime PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(eldoria_client_runtime PUBLIC
    Eldoria::Host
    Eldoria::Render
    Eldoria::Assets
    Eldoria::Network
)

if(ELDORIA_BUILD_CLIENT)
    add_executable(elclient main.cpp)

    target_link_libraries(elclient PRIVATE
        eldoria_client_runtime
    )
endif()
