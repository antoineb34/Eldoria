add_executable(eldoria_gameplay_network_tests
    GameplayIngressTests.cpp
    GameplayPacketTests.cpp
)
target_link_libraries(eldoria_gameplay_network_tests PRIVATE
    Catch2::Catch2WithMain eldoria_server
)
include(Catch)
catch_discover_tests(eldoria_gameplay_network_tests)
