find_package(nlohmann_json 3.11 REQUIRED)

add_executable(elforge_publish main.cpp)
set_target_properties(elforge_publish PROPERTIES OUTPUT_NAME elforge-publish)
target_link_libraries(elforge_publish PRIVATE Eldoria::Forge nlohmann_json::nlohmann_json)
