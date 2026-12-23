#include "live/AssetExport.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "animation/FrameEncoder.h"
#include "animation/FrameSession.h"
#include "animation/FrameStore.h"
#include "assets/model/ModelEncoder.h"
#include "assets/region/RegionEncoder.h"
#include "assets/region/RegionStore.h"
#include "command/RecipeJson.h"
#include "command/StagedInput.h"
#include "definition/DefinitionSession.h"
#include "graphics/image/PngWriter.h"
#include "graphics/model/ModelDocumentBuilder.h"
#include "graphics/model/format/ObjWriter.h"
#include "image/ImageSession.h"
#include "inspection/WorldInspection.h"
#include "inspection/BinaryInspection.h"
#include "midi/MidiStore.h"
#include "live/AssetActions.h"
#include "live/LiveWorkspace.h"
#include "model/ModelSession.h"
#include "publication/CompileOptions.h"

namespace eld::forge::live {
namespace {

using nlohmann::json;
using Bytes = std::vector<std::uint8_t>;

json output(const std::string& format, Bytes bytes) {
    return {{"format",format},{"output",StagedInput{format,std::move(bytes)}.describe()}};
}

assets::region::RegionPayloads regionPayloads(const Workspace& workspace, const json& args) {
    const auto id = recipe::number<assets::region::RegionId>(args.at("id"));
    const auto world = workspace.worldRevision(id);
    const bool named = args.contains("source_draft");
    if (world || named) {
        const auto name = named ? args.at("source_draft").get<std::string>() : world->name;
        const auto& session = workspace.worldInspection(name).session();
        const auto& regions = session.target().regions;
        if (std::ranges::find(regions,id) != regions.end()) return session.exportRegion(id);
        if (named) throw ForgeError(ErrorKind::Target,"The selected region is outside this world draft");
    }
    const auto view = workspace.projectView();
    return assets::region::RegionEncoder{}.encode(*assets::region::RegionStore(*view.cache).read(id));
}

Bytes definitionBytes(const Workspace& workspace, const DefinitionSession& session) {
    const auto target = session.target();
    // Until commit there is no native ID for a private component. Exporting
    // the original slot here would silently lose the new model link.
    if (target.family == DefinitionFamily::Npc && target.id &&
        workspace.projectView().npcOverrides.contains(*target.id))
        throw ForgeError(ErrorKind::Conflict,"Commit private NPC model links before a native export");
    return session.nativeEncoding();
}

}

json encodeSnapshotExport(const cache::Cache& cache, const json& args) {
    Bytes bytes;
    std::string format;
    if (args.at("family") == "midi") {
        recipe::keys(args,{"family","id","view","project_revision","format"});
        format = args.value("format","mid");
        if (format != "mid") recipe::bad("Use format=mid for a normalized MIDI export");
        const auto track = midi::MidiStore(cache).read(recipe::number<std::uint16_t>(args.at("id")));
        if (track->bytes.size() > StagedInput::MaxBytes)
            throw ForgeError(ErrorKind::Target,"Normalized MIDI exceeds the export limit");
        bytes = track->bytes;
    } else {
        auto options = args;
        for (const auto key : {"family","view","project_revision"}) options.erase(key);
        format = options.value("format","native");
        bytes = exportBinary(cache,options);
    }
    if (bytes.empty()) throw ForgeError(ErrorKind::Target,"The selected payload has no bytes to export");
    // The transport envelope contains opaque bytes. The receipt describes
    // their file format separately from the accepted import codecs.
    return {{"format",format},{"size",bytes.size()},{"output",StagedInput{"native",std::move(bytes)}.describe()}};
}

json encodeAssetExport(const Workspace& workspace, const json& args) {
    recipe::keys(args,{"family","id","source_draft","revision","project_revision",
                       "archive","member","frame","format","geometry_only"});
    const auto family = args.at("family").get<std::string>();
    const bool image = family == "texture" || family == "sprite" || family == "title" || family == "image";
    const auto format = args.value("format",image ? "png" : family == "model" ? "obj" : "native");
    if (format != "obj" && args.contains("geometry_only"))
        throw ForgeError(ErrorKind::Recipe,"geometry_only applies to OBJ export");
    if (family != "sprite" && (args.contains("member") || args.contains("archive") || args.contains("frame")))
        throw ForgeError(ErrorKind::Recipe,"Only a sprite has an archive, member and frame");
    if (family == "region") {
        if (format != "native") throw ForgeError(ErrorKind::Recipe,"Regions export as a native pair");
        auto pair = regionPayloads(workspace,args);
        return {{"format","native"},{"output",StagedInput{"terrain",std::move(pair.terrain)}.describe()},
                {"locations_output",StagedInput{"locations",std::move(pair.locations)}.describe()}};
    }

    // Prefer the actual document over its compiled preview. A working image
    // may have alpha or colours which the indexed cache cannot yet represent.
    std::optional<std::string> draft;
    std::optional<CommandTarget> target;
    if (args.contains("source_draft")) {
        if (args.contains("id") || args.contains("member"))
            throw ForgeError(ErrorKind::Recipe,"Choose one export source");
        draft = args.at("source_draft").get<std::string>();
    } else {
        target = assetSourceTarget(args);
        draft = workspace.editorDocument(*target);
    }

    if (image) {
        if (format != "png") throw ForgeError(ErrorKind::Recipe,"Images export as PNG");
        if (draft) {
            const auto& session = workspace.imageInspection(*draft);
            if (assetFamily(session.target()) != family)
                throw ForgeError(ErrorKind::Target,"The image draft belongs to a different family");
            return output(format,graphics::PngWriter{}.encode(session.draft()));
        }
        const auto view = workspace.projectView();
        const ImageSession session(*view.cache,std::get<ImageTarget>(*target));
        return output(format,graphics::PngWriter{}.encode(session.draft()));
    }

    if (family == "model") {
        if (format != "native" && format != "obj")
            throw ForgeError(ErrorKind::Recipe,"Models export as native or OBJ");
        const graphics::ObjWriteOptions options{.geometryOnly=args.value("geometry_only",false)};
        if (draft) {
            const auto& session = workspace.modelInspection(*draft);
            if (format == "obj") return output(format,graphics::ObjWriter{}.write(session.draft().document,options));
            const auto compile = readModelOptions(workspace.committedOptions(*draft));
            return output(format,assets::model::ModelEncoder{}.encode(session.compileWithReport(compile).model));
        }
        const auto view = workspace.projectView();
        const auto id = std::get<StoredModel>(std::get<ModelTarget>(*target)).id;
        const auto model = assets::model::ModelStore(*view.cache).read(id);
        if (format == "native") return output(format,assets::model::ModelEncoder{}.encode(*model));
        return output(format,graphics::ObjWriter{}.write(graphics::ModelDocumentBuilder{}.build(*model),options));
    }

    if (format != "native") throw ForgeError(ErrorKind::Recipe,"Expected native format for this asset");
    if (family == "frame_set") {
        const assets::animation::FrameEncoder encoder;
        if (draft) return output(format,encoder.encode(workspace.frameInspection(*draft).draft()));
        const auto view = workspace.projectView();
        const auto id = std::get<animation::FrameTarget>(*target).fileId.value();
        return output(format,encoder.encode(*assets::animation::FrameStore(*view.cache).read(id)));
    }
    if (draft) {
        const auto& session = workspace.definitionInspection(*draft);
        if (definitionFamilyName(session.target().family) != family)
            throw ForgeError(ErrorKind::Target,"The definition draft belongs to a different family");
        return output(format,definitionBytes(workspace,session));
    }
    const auto view = workspace.projectView();
    const DefinitionSession session(*view.cache,std::get<DefinitionTarget>(*target));
    return output(format,definitionBytes(workspace,session));
}

}
