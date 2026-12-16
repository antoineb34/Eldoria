find_package(nlohmann_json 3.11 REQUIRED)

add_library(eldoria_project_content STATIC
    ProjectContent.cpp
    animation/AnimationPresentationCatalog.cpp
)
target_include_directories(eldoria_project_content PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(eldoria_project_content PUBLIC Eldoria::World nlohmann_json::nlohmann_json)
target_compile_definitions(eldoria_project_content PRIVATE
    "ELDORIA_PROJECT_CONTENT_DIRECTORY=\"${PROJECT_SOURCE_DIR}/content\"")
