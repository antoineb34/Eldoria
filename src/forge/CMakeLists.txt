find_package(nlohmann_json 3.11 REQUIRED)

add_library(eldoria_forge STATIC
    command/CommandExecutor.cpp
    command/CommandReader.cpp
    command/CommandWriter.cpp
    model/ModelBoolean.cpp
    model/ModelDeformation.cpp
    model/ModelEditing.cpp
    model/ModelMeshEditing.cpp
    model/ModelPrimitives.cpp
    model/ModelSession.cpp
    model/ModelTopology.cpp
    model/ModelUv.cpp
    image/ImageAnalysis.cpp
    image/ImageOperation.cpp
    image/ImagePreview.cpp
    image/ImageSelection.cpp
    image/ImageSession.cpp
)
add_library(Eldoria::Forge ALIAS eldoria_forge)
target_include_directories(eldoria_forge PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(eldoria_forge PUBLIC Eldoria::Assets Eldoria::Graphics Eldoria::Render
    PRIVATE nlohmann_json::nlohmann_json)
