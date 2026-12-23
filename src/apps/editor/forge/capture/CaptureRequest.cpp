#include "capture/SceneCapture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <nlohmann/json.hpp>

#include "session/Validation.h"

namespace eld::forge {
namespace {
using nlohmann::json;

constexpr std::array ViewNames{"front","back","left","right","top","three-quarter","iso","ground","orbit","seam","explicit"};

math::Vec3 vector(const json& array) {
    const auto a = array.get<std::array<float,3>>();
    if (array.size() != 3 || !std::ranges::all_of(a,[](float value) { return std::isfinite(value); })) {
        throw ForgeError(ErrorKind::Recipe,"Expected three finite components");
    }
    return {a[0],a[1],a[2]};
}

template<class T>
T unsignedField(const json& value, std::string_view key, T maximum) {
    const auto& node = value.at(key);
    if (!node.is_number_unsigned() || node.get<std::uint64_t>() > maximum) {
        throw ForgeError(ErrorKind::Recipe,"Invalid numeric field: "+std::string(key));
    }
    return node.get<T>();
}

}

CaptureView parseCaptureView(std::string_view name) {
    const auto found = std::ranges::find(ViewNames,name);
    if (found == ViewNames.end()) throw ForgeError(ErrorKind::Recipe,"Unknown capture view");
    return static_cast<CaptureView>(found-ViewNames.begin());
}

CaptureRequest parseCaptureRequest(const json& spec) {
    if (!spec.is_object()) throw ForgeError(ErrorKind::Recipe,"Expected a capture request object");
    constexpr std::array Fields{"style","view","width","height","near","far","vertical_fov_radians","projection",
        "position","rotation_radians","focus","distance","orbit_yaw","orbit_pitch","background_rgba","environment",
        "outputs","region","plane","source_plane","focus_tile","focus_placement","focus_group","model_preview",
        "model_compile","animation_clip","animation_time_ms"};
    for (auto item = spec.begin(); item != spec.end(); ++item) {
        if (std::ranges::find(Fields,item.key()) == Fields.end()) {
            throw ForgeError(ErrorKind::Recipe,"Unknown capture request field: "+item.key());
        }
    }
    if (spec.value("projection","perspective") != "perspective") {
        throw ForgeError(ErrorKind::Recipe,"Capture supports perspective projection");
    }
    CaptureRequest request;
    const auto style = spec.value("style","lit_world");
    if (style == "software_preview") request.style = CaptureStyle::SoftwarePreview;
    else if (style == "gl_preview") request.style = CaptureStyle::OpenGLPreview;
    else if (style != "lit_world") throw ForgeError(ErrorKind::Recipe,"Unknown capture style");
    request.view = parseCaptureView(spec.value("view","three-quarter"));
    auto& camera = request.camera;
    camera.viewportWidth = spec.contains("width") ? unsignedField<unsigned>(spec,"width",2048) : 640;
    camera.viewportHeight = spec.contains("height") ? unsignedField<unsigned>(spec,"height",2048) : 480;
    camera.nearPlane = spec.value("near",.1f);
    camera.farPlane = spec.value("far",4096.f);
    camera.verticalFov = spec.value("vertical_fov_radians",.96f);
    if (request.view == CaptureView::Explicit) {
        camera.position = vector(spec.at("position"));
        camera.rotation = vector(spec.at("rotation_radians"));
    }
    if (spec.contains("focus")) request.focus = vector(spec.at("focus"));
    if (spec.contains("distance")) request.distance = spec.at("distance").get<float>();
    request.orbitYaw = spec.value("orbit_yaw",.65f);
    request.orbitPitch = spec.value("orbit_pitch",.65f);
    if (spec.contains("background_rgba")) {
        const auto& bg = spec.at("background_rgba");
        if (!bg.is_array() || bg.size()!=4 || !std::ranges::all_of(bg,[](const json& x) {
                return x.is_number_unsigned() && x.get<std::uint64_t>() <= 255;
            })) throw ForgeError(ErrorKind::Recipe,"Expected four byte components in background_rgba");
        request.background = {bg[0].get<std::uint8_t>(),bg[1].get<std::uint8_t>(),bg[2].get<std::uint8_t>(),bg[3].get<std::uint8_t>()};
    }
    if (spec.contains("environment")) {
        const auto& e = spec.at("environment");
        render::Environment environment;
        if (e.value("preset","") == "enhanced_classic") {
            environment = {.ambientLight={.69f,.73f,.77f},.sunlightColor={.43f,.37f,.30f},
            .sunlightDirection=math::Vec3{-.52f,.84f,.33f}.normalized(),.fogColor={.31f,.40f,.455f}};
        } else if (e.contains("preset")) throw ForgeError(ErrorKind::Recipe,"Unknown environment preset");
        if (e.contains("ambient")) environment.ambientLight = vector(e.at("ambient"));
        if (e.contains("sun_colour")) environment.sunlightColor = vector(e.at("sun_colour"));
        if (e.contains("sun_direction")) environment.sunlightDirection = vector(e.at("sun_direction")).normalized();
        if (e.contains("fog")) environment.fogColor = vector(e.at("fog"));
        environment.shadows=e.value("shadows",false);
        environment.pixelMipmaps=e.value("pixel_mipmaps",false);
        environment.waterTimeSeconds=e.value("water_time_seconds",0.f);
        request.environment = environment;
    }
    const auto outputs = spec.value("outputs",std::vector<std::string>{});
    for (const auto& output : outputs) {
        if (output == "depth") request.depth = true;
        else if (output == "normals") request.normals = true;
        else if (output == "identification") request.identification = true;
        else if (output == "wireframe") request.wireframe = true;
        else if (output != "world_diagnostics" && output != "color") throw ForgeError(ErrorKind::Recipe,"Unknown requested diagnostic");
    }
    return request;
}

}
