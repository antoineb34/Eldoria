add_executable(eldoria_network_tests
    ProtocolTests.cpp
    TcpSessionTests.cpp
)

target_link_libraries(eldoria_network_tests PRIVATE
    Catch2::Catch2WithMain
    Eldoria::Network
)

eldoria_discover_tests(eldoria_network_tests)

if(TARGET eldoria_server)
    add_executable(eldoria_server_tests MultiplayerServerTests.cpp PlaytestWorldTests.cpp)
    target_link_libraries(eldoria_server_tests PRIVATE Catch2::Catch2WithMain eldoria_server eldoria_project_content)
    eldoria_discover_tests(eldoria_server_tests)

    add_executable(eldoria_online_movement_tests
        OnlineMovementTests.cpp
        ClientSessionTests.cpp
        ${PROJECT_SOURCE_DIR}/src/apps/elclient/network/ClientSession.cpp
        ${PROJECT_SOURCE_DIR}/src/apps/elclient/OnlineMovement.cpp
        ${PROJECT_SOURCE_DIR}/src/apps/elclient/PlayerController.cpp
    )
    target_include_directories(eldoria_online_movement_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/apps/elclient
    )
    target_link_libraries(eldoria_online_movement_tests PRIVATE
        Catch2::Catch2WithMain eldoria_server
    )
    eldoria_discover_tests(eldoria_online_movement_tests)

    add_executable(eldoria_gameplay_tests EquipmentTests.cpp FiremakingTests.cpp GroundItemTests.cpp LootTests.cpp MeleeTests.cpp NpcTests.cpp WoodcuttingTests.cpp)
    target_link_libraries(eldoria_gameplay_tests PRIVATE Catch2::Catch2WithMain Eldoria::Game)
    eldoria_discover_tests(eldoria_gameplay_tests)

endif()

if(TARGET Eldoria::Graphics)
    add_executable(eldoria_interface_tests
        PlaytestClientTests.cpp
        PlaytestEquipmentAppearanceTests.cpp
        ${PROJECT_SOURCE_DIR}/src/apps/elclient/PlaytestControl.cpp
        ClassicInterfaceTests.cpp
        DamageHitsplatTests.cpp
        ${PROJECT_SOURCE_DIR}/src/apps/elclient/interface/DamageHitsplats.cpp
        ${PROJECT_SOURCE_DIR}/src/apps/elclient/GameplayInterfaceAdapter.cpp
        ClassicMinimapTests.cpp
        ${PROJECT_SOURCE_DIR}/src/apps/elclient/interface/ClassicMinimap.cpp
        ${PROJECT_SOURCE_DIR}/src/apps/elclient/interface/ContextMenu.cpp
    )
    target_include_directories(eldoria_interface_tests PRIVATE
        ${PROJECT_SOURCE_DIR}/src/apps
        ${PROJECT_SOURCE_DIR}/src/apps/elclient
    )
    target_link_libraries(eldoria_interface_tests PRIVATE Catch2::Catch2WithMain Eldoria::Graphics Eldoria::Network eldoria_project_content)
    eldoria_discover_tests(eldoria_interface_tests)
endif()

if(TARGET Eldoria::Graphics AND TARGET eldoria_server)
    add_executable(eldoria_playtest_workflow_tests
        PlaytestWorkflowTests.cpp
        ${PROJECT_SOURCE_DIR}/src/apps/elclient/GameplayInterfaceAdapter.cpp
        ${PROJECT_SOURCE_DIR}/src/apps/elclient/PlaytestControl.cpp)
    target_include_directories(eldoria_playtest_workflow_tests PRIVATE ${PROJECT_SOURCE_DIR}/src/apps/elclient)
    target_link_libraries(eldoria_playtest_workflow_tests PRIVATE
        Catch2::Catch2WithMain eldoria_server eldoria_project_content)
    eldoria_discover_tests(eldoria_playtest_workflow_tests)
endif()
