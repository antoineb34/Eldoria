add_executable(eldoria_binary_tests
    ByteUtilitiesTests.cpp
    CompressionTests.cpp
)

target_link_libraries(eldoria_binary_tests PRIVATE
    Eldoria::Binary
    Catch2::Catch2WithMain
)

include(Catch)
catch_discover_tests(eldoria_binary_tests)
