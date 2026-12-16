add_executable(eldoria_cache_tests
    CacheSmokeTests.cpp
)

target_link_libraries(eldoria_cache_tests PRIVATE
    Eldoria::Storage
    Catch2::Catch2WithMain
)


eldoria_discover_tests(eldoria_cache_tests)
