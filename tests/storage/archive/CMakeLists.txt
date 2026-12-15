add_executable(eldoria_archive_tests
    ArchiveTests.cpp
    ArchiveWriterTests.cpp
)

target_link_libraries(eldoria_archive_tests PRIVATE
    Eldoria::Storage
    Catch2::Catch2WithMain
    Threads::Threads
)

include(Catch)

catch_discover_tests(eldoria_archive_tests)
