#include "ModelCommands.h"

#include <algorithm>
#include <iostream>

#include <nlohmann/json.hpp>

#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "graphics/image/PngWriter.h"
#include "model/ModelSession.h"
#include "math/Mat4.h"
#include "render/backend/software/SoftwareRenderer.h"

namespace {

using namespace eld::forge;
using nlohmann::json;

json vector(eld::math::Vec3 point) {
    return {point.x, point.y, point.z};
}

json inspect(const ModelDraft& draft) {
    json result{{"meshes", json::array()}, {"nodes", json::array()}, {"selections", json::object()},
                {"materials", json::array()}, {"textures", draft.document.textures.size()},
                {"skins", draft.document.skins.size()}, {"animations", draft.document.animations.size()}};
    for (const auto& mesh : draft.document.meshes) {
        json out{{"id", mesh.id}, {"name", mesh.name}, {"vertices", json::array()},
                 {"edges", json::array()}, {"faces", json::array()}};
        for (const auto& vertex : mesh.vertices) {
            out["vertices"].push_back({{"id", vertex.id}, {"position", vector(vertex.position)}});
        }
        for (const auto& edge : mesh.edges) {
            out["edges"].push_back({{"id", edge.id}, {"vertices", {edge.a, edge.b}}});
        }
        for (const auto& face : mesh.faces) {
            auto loop = json::array();
            for (const auto& corner : face.corners) {
                loop.push_back({{"id", corner.id}, {"vertex", corner.vertex}, {"edge", corner.edge}});
            }
            out["faces"].push_back({{"id", face.id}, {"corners", std::move(loop)},
                {"material", face.material ? json(*face.material) : json(nullptr)}});
        }
        result["meshes"].push_back(std::move(out));
    }
    for (const auto& node : draft.document.nodes) {
        result["nodes"].push_back({{"id", node.id}, {"name", node.name},
            {"parent", node.parent ? json(*node.parent) : json(nullptr)},
            {"mesh", node.mesh ? json(*node.mesh) : json(nullptr)}});
    }
    for (const auto& material : draft.document.materials) {
        result["materials"].push_back({{"id", material.id}, {"name", material.name},
            {"color", vector(material.color)}, {"opacity", material.opacity}});
    }
    for (const auto& [name, selection] : draft.selections) {
        const auto element = selection.kind == ElementKind::Vertex ? "vertex" :
            selection.kind == ElementKind::Edge ? "edge" : "face";
        result["selections"][name] = {{"mesh", selection.mesh}, {"element", element}, {"ids", selection.ids}};
    }
    return result;
}

eld::graphics::RgbaImage frame(std::shared_ptr<const eld::render::RenderModel> model) {
    eld::render::RenderScene scene;
    auto& camera = scene.camera;
    camera.viewportWidth = 512;
    camera.viewportHeight = 512;
    camera.rotation = {0.48f, 0.63f, 0};
    if (model->bounds) {
        const auto& bounds = *model->bounds;
        const auto center = (bounds.minimum + bounds.maximum) * 0.5f;
        const auto radius = std::max(1.0f, (bounds.maximum - bounds.minimum).length() * 0.5f);
        const auto basis = eld::math::Mat4::rotationX(camera.rotation.x) * eld::math::Mat4::rotationY(camera.rotation.y);
        const auto forward = basis.transformPoint({0, 0, 1});
        camera.position = center - forward * (radius * 3.1f);
        camera.nearPlane = radius * 0.1f;
        camera.farPlane = radius * 8.0f;
    }
    scene.objects.push_back({.model = std::move(model)});
    const auto rendered = eld::render::SoftwareRenderer{}.render(scene, {23, 26, 34, 255});
    const auto& color = rendered.color();
    eld::graphics::RgbaImage image{color.width(), color.height(), {}};
    for (const auto& pixel : std::span(color.data(), std::size_t(color.width()) * color.height())) {
        image.pixels.push_back({pixel.red, pixel.green, pixel.blue, pixel.alpha});
    }
    return image;
}

}

int runModelCommands(const std::filesystem::path& cache, std::string_view action,
                     const CommandSequence& original, std::span<char*> arguments) {
    auto sequence = original;
    eld::graphics::ModelCompileOptions compile;
    eld::graphics::ModelWriteOptions write;
    std::vector<std::string_view> positional;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string_view argument = arguments[i];
        if (argument == "--quantize") compile.quantizeColor = compile.quantizeAlpha = true;
        else if (argument == "--quantize-positions") compile.quantizePositions = true;
        else if (argument == "--drop-non-native-attributes") compile.dropNonNativeAttributes = true;
        else if (argument == "--geometry-only") write.geometryOnly = true;
        else if (argument == "--append") {
            if (++i == arguments.size()) throw ForgeError(ErrorKind::Recipe, "Append needs a recipe path");
            sequence.append(CommandReader{}.load(arguments[i]));
        } else if (argument.starts_with("--")) throw ForgeError(ErrorKind::Recipe, "Unknown model option " + std::string(argument));
        else positional.push_back(argument);
    }

    if (action == "canonicalize" && positional.size() == 1) {
        CommandWriter{}.save(positional.front(), sequence);
        return 0;
    }
    ModelSession session(eld::cache::Cache(cache), std::get<ModelTarget>(sequence.target));
    CommandExecutor{}.execute(session, sequence);
    if ((action == "execute" || action == "inspect") && positional.empty()) {
        std::cout << inspect(session.draft()).dump(2) << '\n';
    } else if (action == "validate" && positional.empty()) {
        const auto validation = session.validate(compile);
        auto errors = json::array();
        for (const auto& error : validation.errors) {
            errors.push_back({{"category", "compilation"}, {"message", error.message}});
        }
        std::cout << json{{"valid", validation.valid()}, {"errors", errors}}.dump(2) << '\n';
        return validation.valid() ? 0 : 2;
    } else if (action == "preview" && positional.size() == 2) {
        ModelPreviewKind kind;
        if (positional[0] == "editable") kind = ModelPreviewKind::Editable;
        else if (positional[0] == "compiled") kind = ModelPreviewKind::Compiled;
        else throw ForgeError(ErrorKind::Recipe, "Model preview requires editable or compiled");
        eld::graphics::PngWriter{}.write(positional[1], frame(session.preview(kind, compile)));
    } else if (action == "export" && positional.size() == 1) {
        session.exportModel(positional.front(), eld::graphics::ModelFormat::Obj, write);
    } else if (action == "commit" && positional.empty()) {
        const auto result = session.commit(compile);
        std::cout << json{{"model", result.id}, {"created", result.created}, {"store_refreshed", result.storeRefreshed},
                          {"invalidate_model", result.id}}.dump(2) << '\n';
    } else {
        throw ForgeError(ErrorKind::Recipe, "Unknown model action or wrong number of arguments");
    }
    return 0;
}
