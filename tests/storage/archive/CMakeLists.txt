add_executable(eldoria_archive_tests
    ArchiveTests.cpp
    ArchiveWriterTests.cpp
)

target_link_libraries(eldoria_archive_tests PRIVATE
    Eldoria::Storage
    Catch2::Catch2WithMain
    Threads::Threads
)


eldoria_discover_tests(eldoria_archive_tests)
