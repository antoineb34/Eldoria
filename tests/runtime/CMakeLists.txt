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
