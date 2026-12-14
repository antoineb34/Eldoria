add_executable(eldoria_network_tests
    ProtocolTests.cpp
    TcpSessionTests.cpp
)

target_link_libraries(eldoria_network_tests PRIVATE
    Catch2::Catch2WithMain
    Eldoria::Network
)

include(Catch)
catch_discover_tests(eldoria_network_tests)

add_executable(eldoria_server_tests MultiplayerServerTests.cpp)
target_link_libraries(eldoria_server_tests PRIVATE Catch2::Catch2WithMain eldoria_server)
catch_discover_tests(eldoria_server_tests)
