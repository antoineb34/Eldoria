add_executable(eldoria_gameplay_network_tests
    GameplayIngressTests.cpp
    GameplayPacketTests.cpp
    CombatPacketTests.cpp
    GameplaySessionTests.cpp
    ${PROJECT_SOURCE_DIR}/src/apps/elclient/network/ClientSession.cpp
)
target_include_directories(eldoria_gameplay_network_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/src/apps/elclient
)
target_link_libraries(eldoria_gameplay_network_tests PRIVATE
    Catch2::Catch2WithMain eldoria_server
)
eldoria_discover_tests(eldoria_gameplay_network_tests)

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME "Skilling paired relay socket-free checks"
        COMMAND "${Python3_EXECUTABLE}" -B
                "${PROJECT_SOURCE_DIR}/tools/review/skilling-preview/test_paired_replay.py")
endif()

if(Python3_Interpreter_FOUND)
    eldoria_label_test("Skilling paired relay socket-free checks")
endif()
