#include "../../diagnostics/Profile.h"

#include "publication/PublicationPlan.h"

#include <algorithm>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <span>
#include <stdexcept>
#include <tuple>

#include <nlohmann/json.hpp>

#include "animation/AnimationLibrary.h"
#include "animation/FrameSession.h"
#include "command/CommandReader.h"
#include "definition/DefinitionSession.h"
#include "definition/floor/FloorStore.h"
#include "definition/location/LocationStore.h"
#include "definition/sequence/SequenceStore.h"
#include "image/ImageSession.h"
#include "model/ModelDecoder.h"
#include "model/ModelSession.h"
#include "publication/CacheFingerprint.h"
#include "region/RegionStore.h"
#include "world/WorldSession.h"

namespace eld::forge {
namespace {

using Json = nlohmann::json;
using Verification = std::function<void(const cache::Cache&)>;
using FrameIdentity = assets::animation::CreatedFrameSet;

constexpr std::size_t MaxPlanBytes = 16 * 1024 * 1024;
constexpr std::size_t MaxSteps = 128;

void keys(const Json& value, std::initializer_list<std::string_view> allowed) {
    if (!value.is_object()) throw ForgeError(ErrorKind::Recipe, "Expected a publication object");
    for (const auto& [name, field] : value.items()) {
        if (std::ranges::find(allowed, name) == allowed.end()) {
            throw ForgeError(ErrorKind::Recipe, "Unknown publication property " + name);
        }
    }
}

std::string readFile(const std::filesystem::path& file, std::size_t limit = MaxPlanBytes) {
    std::ifstream input(file, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size < 0 || static_cast<std::uint64_t>(size) > limit) {
        throw ForgeError(ErrorKind::Recipe, "Cannot read publication input " + file.string());
    }
    std::string bytes(static_cast<std::size_t>(size), '\0');
    if (!input.seekg(0) || !input.read(bytes.data(), size)) {
        throw ForgeError(ErrorKind::Recipe, "Cannot read complete publication input " + file.string());
    }
    return bytes;
}

std::size_t unsignedField(const Json& value, std::size_t maximum) {
    if (!value.is_number_unsigned() || value.get<std::uint64_t>() > maximum) {
        throw ForgeError(ErrorKind::Recipe, "Publication identity or ordinal is outside its range");
    }
    return value.get<std::size_t>();
}

Json parse(std::string_view source) {
    if (source.size() > MaxPlanBytes) throw ForgeError(ErrorKind::Recipe, "Publication plan exceeds its input limit");
    std::vector<std::set<std::string, std::less<>>> members;
    return Json::parse(source, [&](int depth, auto event, Json& value) {
        if (depth > 32) throw ForgeError(ErrorKind::Recipe, "Publication plan nesting exceeds its limit");
        if (event == Json::parse_event_t::object_start) members.emplace_back();
        if (event == Json::parse_event_t::object_end) members.pop_back();
        if (event == Json::parse_event_t::key && !members.back().insert(value.get<std::string>()).second) {
            throw ForgeError(ErrorKind::Recipe, "Duplicate JSON property in publication plan");
        }
        return true;
    });
}

void verify(bool valid, const char* reason) {
    if (!valid) throw ForgeError(ErrorKind::Publication, reason);
}

std::string fingerprint(const cache::Cache& cache) {
    return cacheFingerprint(cache.list().front().path.parent_path());
}

std::string_view kind(const PublicationIdentity& identity) {
    return std::visit([](const auto& value) -> std::string_view {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, TextureTarget>) return "texture";
        if constexpr (std::is_same_v<T, SpriteTarget>) return "sprite";
        if constexpr (std::is_same_v<T, StoredModel>) return "model";
        if constexpr (std::is_same_v<T, FrameIdentity>) return "frame_set";
        if constexpr (std::is_same_v<T, DefinitionTarget>) return definitionFamilyName(value.family);
        return "region";
    }, identity);
}

std::vector<std::uint16_t> ids(const PublicationIdentity& identity) {
    return std::visit([](const auto& value) -> std::vector<std::uint16_t> {
        using T = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<T, TextureTarget> || std::is_same_v<T, StoredModel>) return {value.id};
        else if constexpr (std::is_same_v<T, SpriteTarget>) return {value.member};
        else if constexpr (std::is_same_v<T, FrameIdentity>) return {value.fileId};
        else if constexpr (std::is_same_v<T, DefinitionTarget>) return {*value.id};
        else return value.regions;
    }, identity);
}

std::string_view definitionReference(std::string_view family, std::string_view field, std::string_view parent) {
    if (parent == "models" || field == "modelId" || field == "inventoryModelId" ||
        field.ends_with("ModelIds") || field == "modelIds") return "model";
    if (field == "textureId") return "texture";
    if (field == "primaryFrameId" || field == "secondaryFrameId") return "frame";
    if (field == "animationId" || field.ends_with("AnimationId") || field == "sequenceId") return "sequence";
    if (field == "morphVarbitId" || field == "varbitId") return "varbit";
    if (field == "morphVarpId" || field == "varpId") return "varp";
    if (field == "morphIds" || field == "morphFallbackId") return family;
    if (field == "noteItemId" || field == "noteTemplateId" || field == "itemId") return "item";
    return {};
}

std::string_view targetReference(const Json& target, std::string_view field) {
    const auto& type = target.at("type").get_ref<const std::string&>();
    if (type == "world" && field == "regions") return "region";
    if (type == "sprite" && field == "member") return "sprite";
    if (type == "import_model" && field == "replace") return "model";
    if (type=="fit_model" && (field=="source" || field=="reference")) return "model";
    if ((type == "definition" && field == "id") || (type == "duplicate_definition" && field == "source_id")) {
        return target.at("family").get_ref<const std::string&>();
    }
    if (field == "id" && (type == "model" || type == "frame_set" || type == "texture")) return type;
    return {};
}

std::string_view commandReference(const Json& target, const Json& command, std::string_view field) {
    const auto type = command.at("type").get_ref<const std::string&>();
    if (type == "retexture" && field == "texture") return "texture";
    if ((type == "place" || type == "select_locations" || type == "place_assembly" || type == "replace_locations") &&
        field == "definition") return "location";
    if ((type == "scatter" || type == "grade_corridor") && (field == "underlay" || field == "overlay")) return "floor";
    if (type == "scatter" && field == "definitions") return "location";
    if ((type == "paint_underlay" || type == "paint_overlay") && field == "value") return "floor";
    if ((type == "copy_plane" || type == "select_region") && field == "region") return "region";
    if (type == "copy_region" && field == "source") return "region";
    if (target.at("type") == "frame_set" && type != "create_frame" &&
        (field == "id" || field == "source" || field == "target")) return "frame";
    return {};
}

void resolveValue(Json& value, const std::vector<PublishedAsset>& prior,
                  const std::function<std::string_view(std::string_view, std::string_view)>& expected,
                  std::string_view field = {}, std::string_view parent = {}) {
    if (value.is_object() && value.contains("ref")) {
        keys(value, {"ref", "kind", "ordinal"});
        const auto name = value.at("ref").get<std::string>();
        const auto type = value.at("kind").get<std::string>();
        if (expected(field, parent) != type || type.empty()) {
            throw ForgeError(ErrorKind::Recipe, "Publication reference kind " + type +
                                             " is invalid for " + std::string(field));
        }
        const auto item = std::ranges::find(prior, name, &PublishedAsset::name);
        if (item == prior.end()) throw ForgeError(ErrorKind::Recipe, "Unknown or forward publication reference " + name);
        if (type == "frame") {
            const auto* frames = std::get_if<FrameIdentity>(&item->identity);
            if (!frames) throw ForgeError(ErrorKind::Recipe, "Frame reference requires a frame set");
            const auto ordinal = unsignedField(value.at("ordinal"), 65535);
            if (ordinal >= frames->frameIds.size()) throw ForgeError(ErrorKind::Recipe, "Frame ordinal outside published set");
            value = frames->frameIds[ordinal];
        } else {
            const auto available = ids(item->identity);
            if (type != kind(item->identity) || available.size() != 1 || value.contains("ordinal")) {
                throw ForgeError(ErrorKind::Recipe, "Publication reference has the wrong identity kind or cardinality");
            }
            value = available.front();
        }
    } else if (value.is_object()) {
        for (auto& [key, child] : value.items()) resolveValue(child, prior, expected, key, field);
    } else if (value.is_array()) {
        for (auto& child : value) resolveValue(child, prior, expected, field, parent);
    }
}

void resolve(Json& step, const std::vector<PublishedAsset>& prior) {
    if (auto it = step.find("native_model"); it != step.end()) {
        if (auto textures = it->find("textures"); textures != it->end()) {
            resolveValue(*textures, prior, [](auto field, auto) -> std::string_view {
                return field == "texture" ? "texture" : "";
            });
        }
        return;
    }
    auto& recipe = step.at("recipe");
    auto& target = recipe.at("target");
    if (target.at("type") == "sprite" && target.at("member").is_object()) {
        const auto name = target.at("member").at("ref").get<std::string>();
        const auto item = std::ranges::find(prior, name, &PublishedAsset::name);
        if (item != prior.end()) {
            if (const auto* sprite = std::get_if<SpriteTarget>(&item->identity)) {
                const auto archive = sprite->archive == assets::image::SpriteArchive::Title ? "title" : "media";
                if (target.at("archive") != archive) {
                    throw ForgeError(ErrorKind::Recipe, "Sprite reference belongs to a different archive");
                }
            }
        }
    }
    resolveValue(target, prior, [&](auto field, auto) { return targetReference(target, field); });
    for (auto& command : recipe.at("commands")) {
        if (command.at("type") == "definition.set") {
            const auto family = target.at("family").get_ref<const std::string&>();
            resolveValue(command.at("fields"), prior, [&](auto field, auto parent) {
                return definitionReference(family, field, parent);
            });
        } else {
            resolveValue(command, prior, [&](auto field, auto) { return commandReference(target, command, field); });
        }
    }
}

graphics::ImageCompileOptions imageOptions(const Json& value) {
    keys(value, {"quantize", "discard_transparent_rgb", "resize_canvas", "preserve_palette",
                 "order", "alpha_threshold", "layout"});
    graphics::ImageCompileOptions options;
    if (value.value("quantize", false)) options.palette = graphics::PalettePolicy::Quantize;
    if (value.value("discard_transparent_rgb", false)) options.transparentRgb = graphics::TransparentRgbPolicy::Discard;
    options.resizeCanvas = value.value("resize_canvas", false);
    options.preservePalette = value.value("preserve_palette", true);
    if (const auto order = value.find("order"); order != value.end()) {
        if (*order == "row_major") options.order = assets::image::PixelOrder::RowMajor;
        else if (*order == "column_major") options.order = assets::image::PixelOrder::ColumnMajor;
        else throw ForgeError(ErrorKind::Recipe, "Invalid indexed image pixel order");
    }
    if (const auto alpha = value.find("alpha_threshold"); alpha != value.end()) {
        options.alphaThreshold = static_cast<std::uint8_t>(unsignedField(*alpha, 255));
    }
    if (const auto layout = value.find("layout"); layout != value.end()) {
        keys(*layout, {"canvas_width", "canvas_height", "offset_x", "offset_y"});
        options.layout = graphics::ImageFrameLayout{
            static_cast<std::uint16_t>(unsignedField(layout->at("canvas_width"), 65535)),
            static_cast<std::uint16_t>(unsignedField(layout->at("canvas_height"), 65535)),
            static_cast<std::uint8_t>(unsignedField(layout->at("offset_x"), 255)),
            static_cast<std::uint8_t>(unsignedField(layout->at("offset_y"), 255))};
    }
    return options;
}

graphics::ModelCompileOptions modelOptions(const Json& value) {
    keys(value, {"quantize_colour", "quantize_alpha",
                 "drop_non_native_attributes", "quantize_positions",
                 "normalize_texture_sampling", "allocate_embedded_textures",
                 "embedded_image_options", "max_uv_error"});
    return {.quantizeColor = value.value("quantize_colour", false),
            .quantizeAlpha = value.value("quantize_alpha", false),
            .dropNonNativeAttributes = value.value("drop_non_native_attributes", false),
            .quantizePositions = value.value("quantize_positions", false),
            .normalizeTextureSampling = value.value("normalize_texture_sampling", false),
            .maxUvError = value.value("max_uv_error", 0.00001)};
}

void validateSequence(const sequence::SequenceDefinition& draft, const sequence::SequenceDefinition& original) {
    if (draft.frames == original.frames && draft.frameStep == original.frameStep) return;
    if (draft.frames.empty() || (draft.frameStep && (*draft.frameStep == 0 || *draft.frameStep > draft.frames.size()))) {
        throw ForgeError(ErrorKind::Compilation, "Sequence loop requires a nonempty timeline and an in-range frame step");
    }
}

bool framesExist(const sequence::SequenceDefinition& definition, const assets::animation::FrameStore& frames) {
    return std::ranges::all_of(definition.frames, [&](const auto& frame) {
        return frames.findFrame(frame.primaryFrameId) &&
            (!frame.secondaryFrameId || frames.findFrame(*frame.secondaryFrameId));
    });
}

}

Json resolvePublicationRecipe(Json recipe, const std::vector<PublishedAsset>& prior) {
    Json step{{"recipe", std::move(recipe)}};
    resolve(step, prior);
    return std::move(step["recipe"]);
}

PublicationPlan PublicationPlan::read(std::string_view source) {
    eld::diagnostics::Scope timing(eld::diagnostics::Stage::RecipeValidation, source.size());
    try {
        const auto document = parse(source);
        keys(document, {"format", "version", "steps"});
        if (document.at("format") != "eldoria.forge.publication" || document.at("version") != 1 ||
            !document.at("version").is_number_unsigned()) {
            throw ForgeError(ErrorKind::Recipe, "Unsupported publication plan format or version");
        }
        const auto& steps = document.at("steps");
        if (!steps.is_array() || steps.empty() || steps.size() > MaxSteps) {
            throw ForgeError(ErrorKind::Recipe, "Invalid publication step count");
        }
        std::set<std::string> names;
        for (const auto& step : steps) {
            keys(step, {"name", "recipe", "options", "native_model", "expect_id"});
            const auto name = step.at("name").get<std::string>();
            if (name.empty() || name.size() > 128 || !names.insert(name).second) {
                throw ForgeError(ErrorKind::Recipe, "Publication names must be unique and nonempty");
            }
            if (step.contains("recipe") == step.contains("native_model")) {
                throw ForgeError(ErrorKind::Recipe, "A step requires one recipe or one native model import");
            }
        }
        return PublicationPlan(document.dump());
    } catch (const Json::exception& error) {
        throw ForgeError(ErrorKind::Recipe, error.what());
    }
}

PublicationPlan PublicationPlan::load(const std::filesystem::path& file) {
    auto plan = read(readFile(file));
    plan.directory_ = std::filesystem::absolute(file).parent_path();
    return plan;
}

PublicationPlan PublicationPlan::readSelfContained(std::string_view json) {
    auto plan = read(json);
    const auto document = Json::parse(plan.document_);
    try {
        for (const auto& step : document.at("steps")) {
            if (step.contains("native_model")) {
                throw ForgeError(ErrorKind::Recipe, "Observation plans cannot import native model files");
            }
            const auto& recipe = step.at("recipe");
            const auto& target = recipe.at("target").at("type");
            if (target == "import" || target == "import_model") {
                throw ForgeError(ErrorKind::Recipe, "Observation plans cannot import image or model files");
            }
            for (const auto& command : recipe.at("commands")) {
                if (command.at("type") == "import_region") {
                    throw ForgeError(ErrorKind::Recipe, "Observation plans cannot import region files");
                }
            }
        }
    } catch (const Json::exception& error) {
        throw ForgeError(ErrorKind::Recipe, error.what());
    }
    return plan;
}

PublicationResult PublicationPlan::inspect(const cache::Cache& cache, const Inspect& inspect,
                                          std::optional<std::string_view> expectedSource) const {
    return execute(cache, cache::StagedEditMode::Validate, expectedSource, std::nullopt, inspect);
}

std::string PublicationPlan::validate(const cache::Cache& cache) const {
    return inspect(cache, {}).sourceSnapshot;
}

PublicationResult PublicationPlan::publish(const cache::Cache& cache,
                                          std::optional<std::string_view> expectedSource,
                                          std::optional<std::string_view> expectedCandidate) const {
    return execute(cache, cache::StagedEditMode::Publish, expectedSource, expectedCandidate, {});
}

PublicationResult PublicationPlan::execute(const cache::Cache& source, cache::StagedEditMode mode,
                                          std::optional<std::string_view> expectedSource,
                                          std::optional<std::string_view> expectedCandidate,
                                          const Inspect& inspect) const {
    eld::diagnostics::Scope timing(eld::diagnostics::Stage::Publication);
    using assets::animation::FrameStore;
    using assets::model::ModelStore;
    using assets::region::RegionStore;
    using assets::image::TextureStore;
    using assets::image::SpriteStore;

    PublicationResult result;
    result.sourceSnapshot = expectedSource ? std::string(*expectedSource) : fingerprint(source);
    const auto document = Json::parse(document_);
    std::vector<Verification> checks;
    std::set<std::tuple<std::string_view, unsigned, std::uint16_t>> destinations;
    try {
        source.editStaged([&](const cache::Cache& staged) {
            if (fingerprint(staged) != result.sourceSnapshot) {
                throw ForgeError(ErrorKind::Conflict, "Native cache changed since the expected publication snapshot");
            }
            for (auto step : document.at("steps")) {
                const auto name = step.at("name").get<std::string>();
                try {
                    resolve(step, result.assets);
                    const auto options = step.value("options", Json::object());
                    std::optional<ModelPublicationReport> conversion;
                    const auto write = [&]() -> PublicationIdentity {
                        if (const auto it = step.find("native_model"); it != step.end()) {
                            keys(options, {});
                            keys(*it, {"file", "textures"});
                            const auto data = readFile(directory_ / it->at("file").get<std::string>());
                            auto model = assets::model::ModelDecoder{}.decode(
                                {reinterpret_cast<const std::uint8_t*>(data.data()), data.size()});
                            const auto bindings = it->value("textures", Json::array());
                            verify(bindings.is_array() && bindings.size() <= 65536, "Invalid native model texture bindings");
                            std::map<std::uint16_t, std::uint16_t> replacements;
                            for (const auto& binding : bindings) {
                                keys(binding, {"source", "texture"});
                                const auto placeholder = static_cast<std::uint16_t>(unsignedField(binding.at("source"), 65535));
                                const auto texture = static_cast<std::uint16_t>(unsignedField(binding.at("texture"), 65535));
                                verify(replacements.emplace(placeholder, texture).second, "Duplicate native model texture binding");
                            }
                            std::set<std::uint16_t> used;
                            for (auto& face : model.faces) {
                                if (!face.textureId) continue;
                                if (const auto binding = replacements.find(*face.textureId); binding != replacements.end()) {
                                    used.insert(binding->first);
                                    face.textureId = binding->second;
                                    face.color = binding->second;
                                }
                            }
                            verify(used.size() == replacements.size(), "Unused native model texture binding");
                            const auto id = ModelStore(staged).create(model);
                            checks.emplace_back([id, model](const auto& cold) {
                                verify(*ModelStore(cold).read(id) == model, "Cold model verification failed");
                                std::optional<TextureStore> textures;
                                for (const auto& face : model.faces) {
                                    if (!face.textureId) continue;
                                    if (!textures) textures.emplace(cold);
                                    verify(textures->contains(*face.textureId), "Native model references an unknown texture");
                                }
                            });
                            return StoredModel{id};
                        }
                        auto recipe = CommandReader{}.read(step.at("recipe").dump());
                        if (!directory_.empty()) CommandReader::resolveImports(recipe, directory_);
                        return std::visit([&](const auto& target) -> PublicationIdentity {
                            using T = std::decay_t<decltype(target)>;
                            if constexpr (std::is_same_v<T, ImageTarget>) {
                                ImageSession session(staged, target);
                                session.execute(recipe);
                                session.requireDestination();
                                auto image = session.compile(imageOptions(options)).image;
                                const auto saved = session.writeDraft(image);
                                if (const auto* texture = std::get_if<TextureTarget>(&saved)) {
                                    checks.emplace_back([id = texture->id, image = std::move(image)](const auto& cold) {
                                        verify(*TextureStore(cold).read(id) == image, "Cold texture verification failed");
                                    });
                                    return *texture;
                                }
                                const auto sprite = std::get<SpriteTarget>(saved);
                                checks.emplace_back([sprite, image = std::move(image)](const auto& cold) {
                                    const auto saved = SpriteStore(cold, sprite.archive).find(sprite.member, sprite.frame);
                                    verify(saved && saved->indexed == image, "Cold sprite group verification failed");
                                });
                                return sprite;
                            } else if constexpr (std::is_same_v<T, ModelTarget>) {
                                ModelSession session(staged, target);
                                session.execute(recipe);
                                auto compile = modelOptions(options);
                                conversion.emplace();

                                if (options.value("allocate_embedded_textures", false)) {
                                    TextureStore textures(staged);
                                    const auto imageCompile = imageOptions(
                                        options.value("embedded_image_options", Json::object()));

                                    std::set<graphics::model::Id> referenced;

                                    for (const auto& material : session.draft().document.materials) {
                                        if (material.baseColorTexture) {
                                            referenced.insert(*material.baseColorTexture);
                                        }
                                    }

                                    for (const auto& texture : session.draft().document.textures) {
                                        if (!referenced.contains(texture.id)) continue;

                                        const auto* rgba =
                                            std::get_if<graphics::RgbaImage>(&texture.source);

                                        if (!rgba) continue;

                                        verify(rgba->width == rgba->height &&
                                               (rgba->width == 64 || rgba->width == 128),
                                               "Embedded texture requires a native 64 or 128 pixel square");

                                        auto compiledImage = graphics::ImageCompiler{}.compile(
                                            *rgba, imageCompile);
                                        auto image = std::move(compiledImage.image);

                                        const auto pixels = graphics::ImageBuilder{}.build(
                                            image, graphics::ImageBounds::Canvas);

                                        const bool opaque = std::ranges::all_of(
                                            pixels.pixels, [](const auto& pixel) {
                                                return pixel.alpha == 255;
                                            });

                                        verify(pixels.width == rgba->width &&
                                               pixels.height == rgba->height,
                                               "Embedded texture conversion changed canvas dimensions");

                                        const auto textureId = textures.create(image);

                                        conversion->embeddedTextures.push_back({
                                            texture.id,
                                            textureId,
                                            pixels.width,
                                            pixels.height,
                                            compiledImage.originalColours,
                                            compiledImage.resultingColours,
                                            compiledImage.quantized,
                                            compiledImage.maxColourError,
                                            compiledImage.meanColourError,
                                            compiledImage.transparencyChanges,
                                            std::move(compiledImage.warnings)
                                        });

                                        verify(destinations.emplace(
                                            "texture", 0, textureId).second,
                                            "Duplicate embedded texture destination");

                                        compile.textures.emplace(
                                            texture.id,
                                            graphics::NativeTextureBinding{textureId, opaque});

                                        checks.emplace_back(
                                            [textureId, image = std::move(image)](const auto& cold) {
                                                verify(*TextureStore(cold).read(textureId) == image,
                                                       "Cold embedded texture verification failed");
                                            });
                                    }
                                } else if (options.contains("embedded_image_options")) {
                                    throw ForgeError(ErrorKind::Recipe,
                                        "Embedded image options require embedded texture allocation");
                                }

                                auto compiled = session.compileWithReport(compile);
                                conversion->geometry = compiled.report;
                                auto model = std::move(compiled.model);
                                const auto id = session.writeDraft(model).id;
                                checks.emplace_back([id, model = std::move(model)](const auto& cold) {
                                    verify(*ModelStore(cold).read(id) == model, "Cold model verification failed");
                                });
                                return StoredModel{id};
                            } else if constexpr (std::is_same_v<T, animation::FrameTarget>) {
                                keys(options, {"allocate_frame_ids"});
                                FrameStore frames(staged);
                                animation::FrameSession session(frames, target);
                                session.execute(recipe);
                                const auto allocate = options.value("allocate_frame_ids", !target.fileId.has_value());
                                if (allocate && target.fileId) {
                                    throw ForgeError(ErrorKind::Recipe, "A frame set update must retain published frame IDs");
                                }
                                FrameIdentity saved{};
                                auto expected = session.draft();
                                if (allocate) {
                                    saved = frames.createAllocatingIds(expected);
                                    for (std::size_t i = 0; i < expected.frames.size(); ++i) {
                                        expected.frames[i].id = saved.frameIds[i];
                                    }
                                } else {
                                    saved.fileId = session.writeDraft(frames);
                                    for (const auto& frame : expected.frames) saved.frameIds.push_back(frame.id);
                                }
                                checks.emplace_back([id = saved.fileId, frames = std::move(expected)](const auto& cold) {
                                    verify(*FrameStore(cold).read(id) == frames, "Cold frame set verification failed");
                                });
                                return saved;
                            } else if constexpr (std::is_same_v<T, DefinitionTarget>) {
                                keys(options, {});
                                DefinitionSession session(staged, target);
                                session.execute(recipe);
                                if (const auto* sequence = std::get_if<sequence::SequenceDefinition>(&session.draft())) {
                                    validateSequence(*sequence, std::get<sequence::SequenceDefinition>(session.original_));
                                }
                                const auto saved = session.writeDraft();
                                checks.emplace_back([saved, expected = session.draft()](const auto& cold) {
                                    verify(DefinitionSession(cold, saved).draft() == expected,
                                           "Cold definition verification failed");
                                    if (const auto* sequence = std::get_if<sequence::SequenceDefinition>(&expected)) {
                                        const FrameStore frames(cold);
                                        // Retain inherited unresolved references on existing definitions.
                                        // The draft validation has already rejected new unresolved references.
                                        if (framesExist(*sequence, frames)) {
                                            const sequence::SequenceStore sequences(cold);
                                            const auto animation = graphics::AnimationLibrary(sequences, frames).get(*saved.id);
                                            verify(animation && animation->frames.size() == sequence->frames.size(),
                                                   "Cold runtime sequence resolution failed");
                                        }
                                    }
                                });
                                return saved;
                            } else {
                                keys(options, {});
                                RegionStore regions(staged);
                                location::LocationStore locations(staged);
                                floor::FloorStore floors(staged);
                                WorldSession session(staged, regions, locations);
                                session.open(target);
                                session.execute(recipe, &floors);
                                auto expected = session.drafts();
                                const auto saved = session.writeDraft(regions);
                                checks.emplace_back([regions = std::move(expected)](const auto& cold) {
                                    const RegionStore store(cold);
                                    for (const auto& draft : regions) {
                                        verify(*store.read(draft.region.id) == draft.region, "Cold region verification failed");
                                    }
                                });
                                return WorldTarget{saved};
                            }
                        }, recipe.target);
                    };
                    auto saved = write();
                    unsigned archive = 0;
                    if (const auto* sprite = std::get_if<SpriteTarget>(&saved)) archive = static_cast<unsigned>(sprite->archive);
                    const auto assigned = ids(saved);
                    if (step.contains("expect_id") &&
                        (assigned.size() != 1 || assigned.front() != unsignedField(step.at("expect_id"), 65535))) {
                        throw ForgeError(ErrorKind::Conflict, "Allocated identity differs from the expected ID");
                    }
                    for (const auto id : assigned) {
                        if (!destinations.emplace(kind(saved), archive, id).second) {
                            throw ForgeError(ErrorKind::Conflict, "Plan writes to the same native asset twice");
                        }
                    }
                    result.assets.push_back({
                        name, std::move(saved), std::move(conversion)
                    });
                } catch (const ForgeError& error) {
                    throw ForgeError(error.kind(), name + ": " + error.what());
                } catch (const Json::exception& error) {
                    throw ForgeError(ErrorKind::Recipe, name + ": " + error.what());
                } catch (const std::exception& error) {
                    throw ForgeError(ErrorKind::Publication, name + ": " + error.what());
                }
            }
        }, [&](const cache::Cache& cold) {
            const eld::diagnostics::Scope verification(eld::diagnostics::Stage::Validation);
            for (const auto& check : checks) check(cold);
            const auto snapshot = fingerprint(cold);
            if (expectedCandidate && snapshot != *expectedCandidate) {
                throw ForgeError(ErrorKind::Conflict, "Candidate differs from the inspected publication snapshot");
            }
            if (result.publishedSnapshot.empty()) {
                result.publishedSnapshot = snapshot;
                if (inspect) inspect(cold, result);
            } else {
                verify(result.publishedSnapshot == snapshot, "Published cache differs from the verified candidate");
            }
        }, mode);
    } catch (const ForgeError&) {
        throw;
    } catch (const std::exception& error) {
        throw ForgeError(ErrorKind::Publication, error.what());
    }
    return result;
}

std::string writePublicationResult(const PublicationResult& result, bool published) {
    auto entries = Json::array();
    for (const auto& asset : result.assets) {
        Json entry{{"name", asset.name}, {"kind", kind(asset.identity)}, {"ids", ids(asset.identity)}};
        if (const auto* frames = std::get_if<FrameIdentity>(&asset.identity)) entry["frame_ids"] = frames->frameIds;
        if (const auto* sprite = std::get_if<SpriteTarget>(&asset.identity)) {
            entry["archive"] = sprite->archive == assets::image::SpriteArchive::Title ? "title" : "media";
            entry["frame"] = sprite->frame;
        }
        if (asset.conversion) {
            const auto& report = *asset.conversion;
            const auto& geometry = report.geometry;
            auto textures = Json::array();

            for (const auto& texture : report.embeddedTextures) {
                textures.push_back({
                    {"source_id", texture.sourceId},
                    {"native_id", texture.nativeId},
                    {"width", texture.width},
                    {"height", texture.height},
                    {"original_colours", texture.originalColours},
                    {"resulting_colours", texture.resultingColours},
                    {"quantized", texture.quantized},
                    {"max_colour_error", texture.maxColourError},
                    {"mean_colour_error", texture.meanColourError},
                    {"transparency_changes", texture.transparencyChanges},
                    {"warnings", texture.warnings}
                });
            }

            entry["conversion"] = {
                {"vertices", geometry.vertices},
                {"faces", geometry.faces},
                {"texture_mappings", geometry.textureMappings},
                {"normalized_sampler_faces", geometry.normalizedSamplerFaces},
                {"max_position_error_native_units", geometry.maxPositionError},
                {"max_uv_error_normalized", geometry.maxUvError},
                {"embedded_textures", std::move(textures)}
            };
        }

        entries.push_back(std::move(entry));
    }
    return Json{{"source_snapshot", result.sourceSnapshot},
                {published ? "published_snapshot" : "candidate_snapshot", result.publishedSnapshot},
                {"assets", std::move(entries)}}.dump();
}

}
