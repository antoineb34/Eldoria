cmake_minimum_required(VERSION 3.20)
project(Eldoria VERSION 0.1.0 LANGUAGES C CXX)

option(ELDORIA_BUILD_CLIENT "Build ElClient" ON)
option(ELDORIA_BUILD_SERVER "Build ElServer" ON)
option(ELDORIA_BUILD_EDITOR "Build ElForge" ON)
option(ELDORIA_BUILD_TOOLS "Build the Forge and dataset tools" ON)
option(BUILD_TESTING "Build Eldoria tests" OFF)
option(ELDORIA_CONSOLIDATION_REVIEW "Enable private consolidation review tools" OFF)
option(ELDORIA_BUILD_BENCHMARKS "Register opt-in performance measurements" OFF)

set(eldoria_graphical OFF)
if(ELDORIA_BUILD_CLIENT OR ELDORIA_BUILD_EDITOR OR ELDORIA_BUILD_TOOLS)
    set(eldoria_graphical ON)
endif()
if(ELDORIA_CONSOLIDATION_REVIEW AND NOT (BUILD_TESTING AND ELDORIA_BUILD_CLIENT))
    message(FATAL_ERROR "ELDORIA_CONSOLIDATION_REVIEW requires BUILD_TESTING and ELDORIA_BUILD_CLIENT")
endif()
if(ELDORIA_BUILD_BENCHMARKS AND NOT (BUILD_TESTING AND eldoria_graphical))
    message(FATAL_ERROR "ELDORIA_BUILD_BENCHMARKS requires tests and a graphical build")
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerOptions)
include(Dependencies)
include(EldoriaTargets)

eldoria_add_component(src/binary)
eldoria_add_component(src/storage)

if(eldoria_graphical OR ELDORIA_BUILD_SERVER)
    eldoria_add_component(src/assets)
    eldoria_add_component(src/world)
endif()
if(ELDORIA_BUILD_CLIENT OR ELDORIA_BUILD_EDITOR OR ELDORIA_BUILD_SERVER OR (eldoria_graphical AND BUILD_TESTING))
    eldoria_add_component(src/protocol)
endif()
if(ELDORIA_BUILD_CLIENT OR ELDORIA_BUILD_EDITOR OR ELDORIA_BUILD_SERVER)
    eldoria_add_component(src/network)
endif()
if(eldoria_graphical OR ELDORIA_BUILD_SERVER)
    eldoria_add_component(src/apps/content)
endif()
if(ELDORIA_BUILD_SERVER OR ELDORIA_BUILD_EDITOR)
    eldoria_add_component(src/game)
    eldoria_add_component(src/apps/elserver)
endif()
if(eldoria_graphical)
    eldoria_add_component(src/math)
    eldoria_add_component(src/host)
    eldoria_add_component(src/render)
    eldoria_add_component(src/graphics)
endif()
if(ELDORIA_BUILD_EDITOR OR ELDORIA_BUILD_TOOLS OR ELDORIA_CONSOLIDATION_REVIEW)
    eldoria_add_component(src/apps/editor/forge)
endif()
if(ELDORIA_BUILD_CLIENT OR ELDORIA_BUILD_EDITOR)
    eldoria_add_component(src/runtime)
endif()
if(ELDORIA_BUILD_CLIENT)
    eldoria_add_component(src/apps/client)
endif()
if(ELDORIA_BUILD_EDITOR)
    eldoria_add_component(src/audio)
    eldoria_add_component(src/apps/elforge)
endif()
if(ELDORIA_BUILD_TOOLS)
    eldoria_add_component(tools/forge)
    eldoria_add_component(tools/dataset_builder)
endif()
if(BUILD_TESTING)
    enable_testing()
    add_subdirectory(tests)
    if(TARGET Eldoria::Protocol)
        add_subdirectory(tools/review/gameplay EXCLUDE_FROM_ALL)
    endif()
endif()


# Native binary inspector operations, independent of ImGui.
if(BUILD_TESTING)
    add_executable(eldoria_binary_inspector_tests
        tests/elforge/BinaryInspectorTests.cpp
    )

    target_compile_features(
        eldoria_binary_inspector_tests PRIVATE cxx_std_20
    )

    target_include_directories(
        eldoria_binary_inspector_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/apps/elforge
    )

    add_test(
        NAME eldoria_binary_inspector
        COMMAND eldoria_binary_inspector_tests
    )

    set_tests_properties(
        eldoria_binary_inspector PROPERTIES
        LABELS "unit;binary-inspection"
    )
endif()

if(BUILD_TESTING)
    add_executable(eldoria_npc_scale_gesture_tests
        tests/elforge/NpcScaleGestureTests.cpp)
    target_compile_features(eldoria_npc_scale_gesture_tests PRIVATE cxx_std_20)
    target_include_directories(eldoria_npc_scale_gesture_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/apps/elforge)
    add_test(NAME eldoria_npc_scale_gesture COMMAND eldoria_npc_scale_gesture_tests)
    set_tests_properties(eldoria_npc_scale_gesture PROPERTIES LABELS "unit;elforge")
endif()

if(BUILD_TESTING)
    add_executable(eldoria_frame_editor_tests tests/elforge/FrameEditorTests.cpp)
    target_compile_features(eldoria_frame_editor_tests PRIVATE cxx_std_20)
    target_include_directories(eldoria_frame_editor_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/assets
        ${CMAKE_CURRENT_SOURCE_DIR}/src/apps/elforge
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/src/graphics)
    add_test(NAME eldoria_frame_editor COMMAND eldoria_frame_editor_tests)
    set_tests_properties(eldoria_frame_editor PROPERTIES LABELS "unit;elforge;animation-tools")

    add_executable(eldoria_image_canvas_tests tests/elforge/ImageCanvasTests.cpp)
    target_compile_features(eldoria_image_canvas_tests PRIVATE cxx_std_20)
    target_include_directories(eldoria_image_canvas_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/apps/elforge
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/src/graphics)
    add_test(NAME eldoria_image_canvas COMMAND eldoria_image_canvas_tests)
    set_tests_properties(eldoria_image_canvas PROPERTIES LABELS "unit;elforge;pixel-tools")

    add_executable(eldoria_workspace_tabs_tests tests/elforge/WorkspaceTabsTests.cpp)
    target_compile_features(eldoria_workspace_tabs_tests PRIVATE cxx_std_20)
    target_include_directories(eldoria_workspace_tabs_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/apps/elforge
        ${CMAKE_CURRENT_SOURCE_DIR}/src)
    add_test(NAME eldoria_workspace_tabs COMMAND eldoria_workspace_tabs_tests)
    set_tests_properties(eldoria_workspace_tabs PROPERTIES LABELS "unit;elforge;handoff")

    add_executable(eldoria_editor_foundation_tests tests/elforge/EditorFoundationTests.cpp)
    target_compile_features(eldoria_editor_foundation_tests PRIVATE cxx_std_20)
    target_include_directories(eldoria_editor_foundation_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/apps/elforge
        ${CMAKE_CURRENT_SOURCE_DIR}/src)
    add_test(NAME eldoria_editor_foundation COMMAND eldoria_editor_foundation_tests)
    set_tests_properties(eldoria_editor_foundation PROPERTIES LABELS "unit;elforge")
endif()
