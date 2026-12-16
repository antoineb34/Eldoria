if(ASSET_LINK_LIBRARIES MATCHES "(^|;)(Eldoria::(World|Graphics|Render|Forge)|eldoria_(world|graphics|render|forge))(;|$)")
    message(FATAL_ERROR "Assets links against a consumer module: ${ASSET_LINK_LIBRARIES}")
endif()

if(ASSET_INCLUDE_DIRECTORIES MATCHES "/src/(world|graphics|render|forge)(/|;|$)")
    message(FATAL_ERROR "Assets can include headers from a consumer module: ${ASSET_INCLUDE_DIRECTORIES}")
endif()

file(GLOB_RECURSE asset_sources "${ASSET_SOURCE_DIR}/*.cpp" "${ASSET_SOURCE_DIR}/*.h")
foreach(source IN LISTS asset_sources)
    file(STRINGS "${source}" consumer_includes
        REGEX "^[ \t]*#[ \t]*include[ \t]*[<\"]([^>\"]*/)?(world|graphics|render|forge)/")
    if(consumer_includes)
        message(FATAL_ERROR "Consumer include in ${source}: ${consumer_includes}")
    endif()
endforeach()
