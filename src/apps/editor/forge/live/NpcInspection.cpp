#include "live/NpcInspection.h"
#include "publication/CompileOptions.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

#include "animation/FrameStore.h"
#include "assets/model/ModelDecoder.h"
#include "assets/model/ModelEncoder.h"
#include "binary/ByteWriter.h"
#include "capture/SceneCapture.h"
#include "definition/DefinitionReferences.h"
#include "definition/DefinitionSession.h"
#include "definition/npc/NpcStore.h"
#include "definition/sequence/SequenceStore.h"
#include "graphics/animation/AnimationBuilder.h"
#include "graphics/animation/ModelAnimator.h"
#include "graphics/image/PngWriter.h"
#include "graphics/model/ModelBuilder.h"
#include "graphics/model/ModelDocumentBuilder.h"
#include "model/ModelSession.h"
#include "render/picking/ScenePicker.h"
#include "session/Validation.h"

namespace eld::forge::live {
namespace {
using nlohmann::json;
using NativeModel = assets::model::Model;

void requireKeys(const json& args, std::initializer_list<std::string_view> valid) {
    if (!args.is_object()) throw ForgeError(ErrorKind::Recipe,"Expected inspection arguments");
    for (const auto& [key,value] : args.items())
        if (std::ranges::find(valid,key) == valid.end())
            throw ForgeError(ErrorKind::Recipe,"Unknown inspection argument: " + key);
}

std::uint16_t number(const json& args, std::string_view key, unsigned maximum = 65535) {
    const auto& value = args.at(key);
    if (!value.is_number_integer() || value < 0 || value.get<std::uint64_t>() > maximum)
        throw ForgeError(ErrorKind::Recipe,"Invalid inspection argument: " + std::string(key));
    return value.get<std::uint16_t>();
}

json optional(const auto& value) {
    return value ? json(*value) : json(nullptr);
}

// Separate projects can share a source snapshot, revision number, component
// counts and camera while their posed surfaces differ. Avoid hashing struct
// padding and keep the identity independent of the host byte order.
std::string surfaceFingerprint(const NativeModel& model) {
    binary::ByteWriter writer;
    writer.writeU64(model.vertices.size());
    for (const auto& vertex : model.vertices) {
        writer.writeU32(std::bit_cast<std::uint32_t>(vertex.x));
        writer.writeU32(std::bit_cast<std::uint32_t>(vertex.y));
        writer.writeU32(std::bit_cast<std::uint32_t>(vertex.z));
    }
    writer.writeU64(model.faces.size());
    for (const auto& face : model.faces) {
        writer.writeU32(face.a);
        writer.writeU32(face.b);
        writer.writeU32(face.c);
        writer.writeU16(face.color);
        writer.writeU16(face.provenance ? face.provenance->originalColor : face.color);
        writer.writeU8(face.priority);
        writer.writeU8(face.alpha);
        writer.writeU8(face.renderType);
        writer.writeU32(face.textureId ? *face.textureId : UINT32_MAX);
        writer.writeU32(face.textureMappingIndex.value_or(UINT32_MAX));
    }
    for (const auto& mapping : model.textureMappings) {
        writer.writeU32(mapping.originVertex);
        writer.writeU32(mapping.uVertex);
        writer.writeU32(mapping.vVertex);
    }
    const auto& data = writer.data();
    return contentFingerprint({reinterpret_cast<const char*>(data.data()),data.size()});
}

json encodedModel(const NativeModel& model) {
    auto bytes = assets::model::ModelEncoder{}.encode(model);
    if (assets::model::ModelDecoder{}.decode(bytes) != model)
        throw ForgeError(ErrorKind::Compilation,"Native model did not round-trip");
    return {{"bytes",std::move(bytes)},{"vertices",model.vertices.size()},{"faces",model.faces.size()}};
}

CaptureRequest npcCapture(json spec) {
    requireKeys(spec,{"style","view","width","height","near","far","vertical_fov_radians","projection",
        "position","rotation_radians","focus","distance","orbit_yaw","orbit_pitch","background_rgba"});
    if (!spec.contains("style")) spec["style"] = "software_preview";
    const auto request = parseCaptureRequest(spec);
    if (request.style != CaptureStyle::SoftwarePreview)
        throw ForgeError(ErrorKind::Recipe,"NPC project capture uses software_preview");
    return request;
}

json applyPose(NativeModel& model, const cache::Cache& cache, const json& args) {
    if (!args.contains("sequence")) {
        if (args.contains("frame")) throw ForgeError(ErrorKind::Recipe,"Specify a sequence before selecting its frame");
        return nullptr;
    }
    const auto id = number(args,"sequence");
    const auto index = args.contains("frame") ? number(args,"frame") : 0;
    const auto definition = sequence::SequenceStore(cache).find(id);
    if (!definition) throw ForgeError(ErrorKind::Target,"Unknown animation sequence");
    const auto animation = graphics::AnimationBuilder{}.build(*definition,assets::animation::FrameStore(cache),id);
    if (std::size_t(index) >= animation->frames.size())
        throw ForgeError(ErrorKind::Selection,"Frame index is outside this sequence");
    // Match ElForge's NPC preview. Native transformations act on the assembled skin groups.
    const auto& sample = animation->frames[index].primary;
    graphics::ModelAnimator{}.applyInPlace(model,sample.frame(),sample.skeleton().slots);
    return {{"sequence",id},{"frame",index},{"frame_id",sample.frame().id},
            {"start_ms",animation->frameStart(index)},{"count",animation->frames.size()}};
}

std::optional<graphics::NpcSurface> sourceFace(const NativeModel& assembled, const render::RenderScene& scene,
                                               std::uint16_t slot, std::uint16_t face) {
    const auto& meshes = scene.objects.front().model->meshes;
    for (std::size_t mesh = 0; mesh < meshes.size(); ++mesh) {
        const auto& ids = meshes[mesh].sourceFaceIds;
        for (std::size_t triangle = 0; triangle < ids.size(); ++triangle) {
            const auto source = graphics::npcSurface(assembled,ids[triangle]);
            if (source && source->slot == slot && source->faceIndex == face)
                return graphics::npcSurface(assembled,scene,{0,mesh,triangle*3,0.f});
        }
    }
    throw ForgeError(ErrorKind::Selection,"No such native face on the selected NPC component");
}

void addSurface(json& selection, const graphics::NpcSurface& surface, const NativeModel& source) {
    selection.update({{"face",surface.faceIndex},{"combined_face",surface.combinedFace},
                      {"mesh",surface.meshIndex},{"material",optional(surface.materialIndex)},
                      {"native_color",surface.originalColor},{"color",surface.color},
                      {"texture_id",optional(surface.textureId)},{"alpha",surface.alpha}});
    const auto document = graphics::ModelDocumentBuilder{}.build(source);
    const auto& mesh = document.meshes.front();
    const auto& face = mesh.faces.at(surface.faceIndex);
    selection["editable"] = {{"identity","native_copy"},{"mesh",mesh.id},
                             {"face",face.id},{"material",optional(face.material)}};
}

}

json modelNative(const ModelSession& session, const json& arguments) {
    const auto compiled = session.compileWithReport(readModelOptions(arguments));
    auto result = encodedModel(compiled.model);
    const auto& report = compiled.report;
    result["conversion"] = {{"vertices",report.vertices},{"faces",report.faces},
        {"texture_mappings",report.textureMappings},{"normalized_sampler_faces",report.normalizedSamplerFaces},
        {"max_position_error",report.maxPositionError},{"max_uv_error",report.maxUvError},
        {"max_uv_error_texels_64",report.maxUvError*64},{"max_uv_error_texels_128",report.maxUvError*128},
        {"u_clamped_triangles",report.uClampedTriangles},
        {"first_u_clamped_face",report.uClampedTriangles ? json(report.firstUClampedFace) : json(nullptr)},
        {"max_colour_error_rgb8",report.maxColorErrorRgb8},
        {"worst_colour_face",report.maxColorErrorRgb8 > 0 ? json(report.worstColorFace) : json(nullptr)}};
    return result;
}

json npcModelUses(const cache::Cache& cache, std::uint16_t modelId, std::uint16_t npcId,
                  std::uint16_t first, std::uint16_t limit, const NpcOverrideMap* projectOverrides) {
    if (limit < 1 || limit > 250) throw ForgeError(ErrorKind::Recipe,"Expected a usage limit of 1 to 250");
    const auto last = static_cast<std::uint16_t>(std::min(65535u,first + 1023u));
    auto usages = json::array(), errors = json::array();
    bool truncated = false;
    const auto scan = [&](DefinitionFamily family, std::uint16_t start, std::uint16_t end, bool selected) {
        try {
            visitDefinitions(cache,family,start,end,[&](std::uint16_t id, const DefinitionDraft& draft) {
                if (!selected && family == DefinitionFamily::Npc && id == npcId) return true;
                const auto append = [&](std::string_view field, const char* part = nullptr, std::size_t slot = 0) {
                    if (usages.size() == limit) {
                        truncated = true;
                        return false;
                    }
                    json use{{"family",definitionFamilyName(family)},{"id",id},{"field",field},{"name",""}};
                    if (part) use.update({{"part",part},{"slot",slot}});
                    std::visit([&](const auto& value) {
                        if constexpr (requires { value.name; }) use["name"] = value.name;
                    },draft);
                    usages.push_back(std::move(use));
                    return true;
                };
                if (const auto* npc = std::get_if<eld::npc::NpcDefinition>(&draft)) {
                    for (const bool head : {false,true}) {
                        const auto& ids = head ? npc->headModelIds : npc->modelIds;
                        for (std::size_t slot = 0; slot < ids.size(); ++slot) {
                            if (ids[slot] != modelId) continue;
                            if (projectOverrides && projectOverrides->contains(id) &&
                                projectOverrides->at(id).contains({head,static_cast<std::uint16_t>(slot)})) continue;
                            if (!append(head ? "headModelIds" : "modelIds",head ? "head" : "body",slot)) return false;
                        }
                    }
                    for (std::size_t i = 0; i < npc->additionalModelIds.size(); ++i)
                        if (npc->additionalModelIds[i] == modelId && !append("additionalModelIds","additional",i))
                            return false;
                } else {
                    for (const auto& [field,ref] : definitionReferences(draft))
                        if (ref.asset == DefinitionReferenceFamily::Model && ref.id == modelId && !append(field))
                            return false;
                }
                return true;
            });
        } catch (const std::exception& issue) {
            errors.push_back({{"family",definitionFamilyName(family)},{"message",issue.what()}});
        }
    };
    scan(DefinitionFamily::Npc,npcId,npcId,true);
    for (const auto family : {DefinitionFamily::Npc,DefinitionFamily::Location,DefinitionFamily::Item,
                              DefinitionFamily::IdentityKit,DefinitionFamily::SpotAnimation}) {
        if (truncated) break;
        scan(family,first,last,false);
    }
    return {{"model",modelId},{"coverage","partial"},{"usages",std::move(usages)},{"errors",std::move(errors)},
            {"first",first},{"last",last},{"limit",limit},{"truncated",truncated},
            {"next_first",truncated || last == 65535 ? json(nullptr) : json(last+1)}};
}

json inspectNpc(const cache::Cache& cache, const json& args,
                std::uint64_t projectRevision, std::string_view sourceSnapshot,
                const graphics::NpcModelOverrides& overrides, const NpcOverrideMap* projectOverrides) {
    requireKeys(args,{"id","part","view","slot","face","x","y","sequence","frame","capture","preview",
                      "native","project_revision","pose_id","uses","first","limit"});
    if (args.contains("project_revision") &&
        (!args.at("project_revision").is_number_integer() || args.at("project_revision") != projectRevision))
        throw ForgeError(ErrorKind::Conflict,"Project changed. Inspect the NPC again.");
    const auto id = number(args,"id");
    const auto part = args.value("part","body");
    if (part != "body" && part != "head") throw ForgeError(ErrorKind::Recipe,"Expected NPC part body or head");
    const bool head = part == "head";
    const bool pixel = args.contains("x");
    const bool native = args.value("native",false);
    const bool uses = args.value("uses",false);
    if (pixel != args.contains("y")) throw ForgeError(ErrorKind::Recipe,"Provide both pixel coordinates");
    if (args.contains("face") && !args.contains("slot"))
        throw ForgeError(ErrorKind::Recipe,"A native face requires the component slot");
    if ((native || uses) && !pixel && !args.contains("slot"))
        throw ForgeError(ErrorKind::Recipe,"Choose a component for native encoding or reference inspection");
    if (!uses && (args.contains("first") || args.contains("limit")))
        throw ForgeError(ErrorKind::Recipe,"Usage paging requires uses=true");
    const auto request = npcCapture(args.value("capture",json::object()));
    const auto npc = eld::npc::NpcStore(cache).find(id);
    if (!npc) throw ForgeError(ErrorKind::Target,"Unknown NPC");
    const auto& ids = head ? npc->headModelIds : npc->modelIds;
    std::optional<std::uint16_t> slot, face;
    if (args.contains("slot")) {
        slot = number(args,"slot");
        if (*slot >= ids.size()) throw ForgeError(ErrorKind::Selection,"Slot is outside this NPC component list");
    }
    if (args.contains("face")) face = number(args,"face");
    assets::model::ModelStore models(cache);
    const auto source = [&](std::uint16_t index) {
        const auto override = overrides.find({head,index});
        return override == overrides.end() ? models.find(ids.at(index)) : override->second.model;
    };
    auto components = json::array();
    for (std::uint16_t index = 0; index < ids.size(); ++index) {
        const auto model = source(index);
        const auto override = overrides.find({head,index});
        const auto draft = override == overrides.end() ? json(nullptr) : json(override->second.draft);
        components.push_back({{"part",part},{"slot",index},{"model",ids[index]},{"model_id",ids[index]},
                              {"draft",draft},{"available",bool(model)},{"faces",model ? model->faces.size() : 0}});
    }
    auto assembled = graphics::NpcAppearanceBuilder{}.build(*npc,models,head,overrides);
    if (!assembled) throw ForgeError(ErrorKind::Target,"NPC has no available models for this part");
    const auto pose = applyPose(*assembled,cache,args);
    const assets::image::TextureStore images(cache);
    graphics::TextureLibrary textures(images);
    auto scene = modelCaptureScene({.model=graphics::ModelBuilder(textures).build(*assembled)},
                                   std::to_string(projectRevision));
    scene.scene.camera = resolveCamera(scene,request);
    auto metadata = captureMetadata(scene,request,{.camera=scene.scene.camera,
        .renderer="Eldoria SoftwareRenderer",.driver="CPU"});
    // A pixel only identifies a surface in one captured pose, camera and project view.
    // The index and pixel are deliberately outside this key so a client can pick again.
    const auto poseId = contentFingerprint(json::array({sourceSnapshot,projectRevision,args.value("view","working"),
                                                       id,part,components,pose,metadata,surfaceFingerprint(*assembled)}).dump());
    if (args.contains("pose_id") && args.at("pose_id") != poseId)
        throw ForgeError(ErrorKind::Conflict,"NPC pose or capture changed. Inspect the NPC again.");

    std::optional<graphics::NpcSurface> surface;
    if (pixel) {
        const auto x = number(args,"x",scene.scene.camera.viewportWidth-1);
        const auto y = number(args,"y",scene.scene.camera.viewportHeight-1);
        metadata["pixel"] = {x,y};
        const auto hit = render::ScenePicker{}.pick(scene.scene,x+.5f,y+.5f,render::PickingProjection::SoftwarePreview);
        if (hit) {
            surface = graphics::npcSurface(*assembled,scene.scene,*hit);
            metadata["depth"] = hit->depth;
        }
        if (slot && (!surface || surface->slot != *slot || (face && surface->faceIndex != *face)))
            throw ForgeError(ErrorKind::Conflict,"Pixel does not match the expected NPC component");
        if (surface) slot = surface->slot;
    } else if (face) {
        surface = sourceFace(*assembled,scene.scene,*slot,*face);
    }

    json result{{"id",id},{"part",part},{"name",npc->name},{"components",std::move(components)},
                {"selection",nullptr},{"pose",pose},{"pose_id",poseId},{"project_revision",projectRevision},
                {"capture",std::move(metadata)}};
    if (slot) {
        const auto model = source(*slot);
        if (!model) throw ForgeError(ErrorKind::Target,"NPC component model is unavailable");
        auto selection = result.at("components").at(*slot);
        if (surface) addSurface(selection,*surface,*model);
        result["selection"] = std::move(selection);
        if (native) result["native"] = encodedModel(*model);
        if (uses) result["uses"] = npcModelUses(cache,ids[*slot],id,
            args.contains("first") ? number(args,"first") : 0,
            args.contains("limit") ? number(args,"limit",250) : 100,projectOverrides);
    }
    if (args.value("preview",false)) {
        const auto rendered = capture(scene,request);
        result["png"] = json::binary(graphics::PngWriter{}.encode(rendered.color));
    }
    return result;
}

}
