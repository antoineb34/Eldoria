find_package(Python3 REQUIRED COMPONENTS Interpreter)

# Record real in-tree targets and configured link interfaces. Global include
# directory visibility is checked separately through actual source imports.
function(collect_engine_targets directory)
    file(RELATIVE_PATH relative "${PROJECT_SOURCE_DIR}" "${directory}")
    if(relative MATCHES "^src/([^/]+)")
        set(layer "${CMAKE_MATCH_1}")
        if(relative MATCHES "^src/apps/editor/forge(/|$)")
            set(layer "forge")
        elseif(relative MATCHES "^src/apps/content(/|$)")
            set(layer "app-content")
        elseif(relative MATCHES "^src/apps/(client|editor|elclient|elforge|elserver)(/|$)")
            set(layer "${CMAKE_MATCH_1}")
        endif()
        get_property(targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
        foreach(target IN LISTS targets)
            set(owner "${layer}")
            if(target STREQUAL "eldoria_runtime_network")
                set(owner "runtime-network")
            elseif(target STREQUAL "eldoria_runtime_offline")
                set(owner "runtime-offline")
            endif()
            get_target_property(links "${target}" LINK_LIBRARIES)
            get_target_property(interface "${target}" INTERFACE_LINK_LIBRARIES)
            file(APPEND "${architecture_graph}" "${target}\t${owner}\t${links};${interface}\n")
        endforeach()
    endif()
    get_property(children DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(child IN LISTS children)
        if(child MATCHES "^${PROJECT_SOURCE_DIR}/src/")
            collect_engine_targets("${child}")
        endif()
    endforeach()
endfunction()

set(architecture_graph "${CMAKE_CURRENT_BINARY_DIR}/engine-targets.tsv")
file(WRITE "${architecture_graph}" "")
collect_engine_targets("${PROJECT_SOURCE_DIR}")

add_test(NAME "Engine module dependencies follow the approved layering"
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/check_dependencies.py"
            "${PROJECT_SOURCE_DIR}" "${PROJECT_BINARY_DIR}/compile_commands.json" "${architecture_graph}")
set_tests_properties("Engine module dependencies follow the approved layering" PROPERTIES LABELS architecture)

add_test(NAME "Qualification rejects incomplete or interrupted runs"
    COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/tools/review/consolidation/test_qualification.py")
set_tests_properties("Qualification rejects incomplete or interrupted runs" PROPERTIES LABELS "architecture;qualification")
