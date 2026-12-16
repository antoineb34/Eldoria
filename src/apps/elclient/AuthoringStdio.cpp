#include "AuthoringStdio.h"

#include "Client.h"
#include "SceneryEditor.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cctype>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <numbers>
#include <poll.h>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <unistd.h>
#include <utility>
#include <vector>

namespace eld::client {
namespace {

using namespace eld::forge;
using eld::world::TerrainLayerPosition;
using eld::world::TilePosition;
using eld::world::World;

constexpr int MapSize = 256 * World::RegionSize;
constexpr std::size_t LineLimit = 8192;
constexpr float DegreesToRadians = std::numbers::pi_v<float> / 180;
constexpr std::size_t CatalogPageSize = 64;

std::string cleanText(std::string value)
{
    for (auto& character : value) {
        if (character == '\n' || character == '\r') {
            character = ' ';
        }
    }
    return value;
}

template<class Number>
Number number(std::string_view text, std::string_view label)
{
    Number value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || error != std::errc{} || end != text.data() + text.size()) {
        throw std::invalid_argument("Invalid " + std::string(label));
    }
    return value;
}

class Arguments {
public:
    explicit Arguments(std::istream& stream)
    {
        while (stream >> std::ws && stream.peek() != std::char_traits<char>::eof()) {
            std::string value;
            if (!(stream >> std::quoted(value))) {
                throw std::invalid_argument("Malformed quoted argument");
            }
            values_.push_back(std::move(value));
        }
    }

    bool empty() const { return cursor_ == values_.size(); }

    std::string_view next(std::string_view label)
    {
        if (empty()) {
            throw std::invalid_argument("Missing " + std::string(label));
        }
        return values_[cursor_++];
    }

    int integer(std::string_view label, int min, int max)
    {
        const int value = number<int>(next(label), label);
        if (value < min || value > max) {
            throw std::invalid_argument(std::string(label) + " out of range");
        }
        return value;
    }

    TerrainLayerPosition layer()
    {
        return {integer("x", 0, MapSize - 1), integer("y", 0, MapSize - 1), integer("plane", 0, 3)};
    }

    void requireEnd() const
    {
        if (!empty()) {
            throw std::invalid_argument("Unexpected extra argument");
        }
    }

    void checkGeneration(EditGeneration current)
    {
        constexpr std::string_view prefix = "if_generation=";
        if (!empty() && values_.back().starts_with(prefix)) {
            const auto expected = number<EditGeneration>(std::string_view(values_.back()).substr(prefix.size()),
                                                          "edit generation");
            if (expected != current) {
                throw std::invalid_argument("Stale edit generation");
            }
            values_.pop_back();
        }
    }

private:
    std::vector<std::string> values_;
    std::size_t cursor_ = 0;
};

void writeLayer(std::ostream& out, TerrainLayerPosition position)
{
    out << position.x << ',' << position.y << ',' << position.sourcePlane;
}

void writeTile(std::ostream& out, TilePosition position)
{
    out << position.x << ',' << position.y << ',' << position.plane;
}

void writePlacement(std::ostream& out, const Placement& placement, const WorldSession& editor)
{
    out << " placement=" << static_cast<std::uint64_t>(placement.id) << ',' << placement.spawn.definitionId
        << ',' << unsigned(placement.spawn.shape) << ',' << unsigned(placement.spawn.rotation) << ',';
    writeLayer(out, WorldSession::anchor(placement));
    const auto* group = editor.groupFor(placement.id);
    out << ',' << (group ? static_cast<std::uint64_t>(group->id) : 0);
}

void inspectTiles(Arguments& args, std::ostream& out, const World& world, const WorldSession& editor)
{
    const int x = args.integer("x", 0, MapSize - 1);
    const int y = args.integer("y", 0, MapSize - 1);
    const int width = args.integer("width", 1, std::min(16, MapSize - x));
    const int height = args.integer("height", 1, std::min(16, MapSize - y));
    const int plane = args.integer("source plane", 0, 3);
    args.requireEnd();
    std::set<std::uint16_t> owners;
    for (int east = x; east < x + width; ++east) {
        for (int north = y; north < y + height; ++north) {
            const TerrainLayerPosition layer{east, north, plane};
            const auto* region = world.regionAt({east, north, 0});
            if (!region || !region->contains(layer)) {
                out << " unloaded=";
                writeLayer(out, layer);
                continue;
            }
            owners.insert(region->id);
            const auto& origin = region->origin();
            const auto source = editor.terrainSnapshot(region->id);
            const auto& raw = source->tile(plane, {east - origin.x, north - origin.y});
            const auto& tile = region->tile(layer);
            const auto [sw, se, ne, nw] = region->cornerHeights(layer);
            const TilePosition effective{east, north, tile.scenePlane};
            out << " tile=";
            writeLayer(out, layer);
            out << ',' << unsigned(tile.scenePlane) << ',' << unsigned(raw.underlay) << ','
                << unsigned(raw.overlay) << ',' << unsigned(raw.shape) << ','
                << unsigned(raw.rotation) << ',' << unsigned(raw.flags) << ','
                << region->collision.blocked(effective) << ',' << sw << ',' << se << ',' << ne << ',' << nw;
            for (const auto& [dx, dy] : {std::pair{0, 1}, std::pair{1, 0}, std::pair{0, -1}, std::pair{-1, 0}}) {
                out << ',' << world.canMove(effective, {east + dx, north + dy, tile.scenePlane});
            }
        }
    }
    for (const auto owner : owners) {
        const auto& spawns = editor.spawns(owner);
        for (std::size_t index = 0; index < spawns.size(); ++index) {
            const auto placement = editor.placementAt(owner, index);
            if (!placement) {
                continue;
            }
            const auto anchor = WorldSession::anchor(*placement);
            if (anchor.sourcePlane == plane && anchor.x >= x && anchor.x < x + width &&
                anchor.y >= y && anchor.y < y + height) {
                writePlacement(out, *placement, editor);
            }
        }
    }
}

std::string lower(std::string value)
{
    std::ranges::transform(value, value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

void inspectCatalog(Arguments& args, std::ostream& out, const SceneryEditor& editor,
                    const eld::floor::FloorStore& floors)
{
    const auto type = args.next("catalog type");
    const auto query = lower(std::string(args.next("query")));
    const auto offset = args.empty() ? 0 : number<std::size_t>(args.next("offset"), "offset");
    args.requireEnd();

    std::size_t total = 0;
    const auto onPage = [&] {
        const auto index = total++;
        return index >= offset && index - offset < CatalogPageSize;
    };
    if (type == "scenery") {
        for (const auto& entry : editor.catalog()) {
            if (entry.search.find(query) != std::string::npos && onPage()) {
                out << " scenery=" << std::quoted(std::to_string(entry.definition) + ',' +
                    std::to_string(entry.shape) + ',' + cleanText(entry.label));
            }
        }
    } else if (type == "floor") {
        for (const auto id : floors.listIds()) {
            if (id >= 255) {
                continue;
            }
            const auto label = std::to_string(id + 1) + ',' + cleanText(floors.read(id)->name);
            if (lower(label).find(query) != std::string::npos && onPage()) {
                out << " floor=" << std::quoted(label);
            }
        }
    } else {
        throw std::invalid_argument("Expected scenery or floor catalog");
    }
    out << " matches=" << total;
}

void inspectGroup(Arguments& args, std::ostream& out, const WorldSession& editor)
{
    const auto id = PlacementGroupId{number<std::uint64_t>(args.next("group id"), "group id")};
    args.requireEnd();
    const auto found = editor.groups().find(id);
    if (found == editor.groups().end()) {
        throw std::invalid_argument("Unknown group");
    }
    const auto& group = found->second;
    out << " name=" << std::quoted(cleanText(group.name)) << " pivot=";
    writeLayer(out, group.pivot);
    for (const auto member : group.members) {
        out << " member=" << static_cast<std::uint64_t>(member);
    }
}

TerrainStroke parseBrush(Arguments& args, EditGeneration generation)
{
    constexpr std::array operations{std::string_view("raise"), std::string_view("lower"),
        std::string_view("flatten"), std::string_view("smooth"), std::string_view("paint"),
        std::string_view("solid")};
    const auto operation = std::ranges::find(operations, args.next("brush operation"));
    if (operation == operations.end()) {
        throw std::invalid_argument("Unknown brush operation");
    }
    TerrainStroke stroke;
    stroke.generation = generation;
    stroke.sourcePlane = args.integer("source plane", 0, 3);
    auto& brush = stroke.brush;
    constexpr std::array brushOperations{TerrainBrushOperation::Raise, TerrainBrushOperation::Lower,
        TerrainBrushOperation::Flatten, TerrainBrushOperation::Smooth, TerrainBrushOperation::Paint,
        TerrainBrushOperation::SetSolid};
    brush.operation = brushOperations[operation - operations.begin()];
    brush.radius = number<double>(args.next("radius"), "radius");
    if (!(brush.radius >= 0.5 && brush.radius <= 12)) {
        throw std::invalid_argument("Editor brush radius must be between 0.5 and 12");
    }
    while (!args.empty()) {
        const auto token = args.next("dab or brush option");
        const auto equals = token.find('=');
        if (equals == std::string_view::npos) {
            const auto comma = token.find(',');
            if (comma == std::string_view::npos || stroke.dabs.size() >= 128) {
                throw std::invalid_argument("Expected x,y dab (limit 128)");
            }
            stroke.dabs.push_back({number<double>(token.substr(0, comma), "dab x"),
                                   number<double>(token.substr(comma + 1), "dab y")});
            continue;
        }

        const auto key = token.substr(0, equals);
        const auto value = token.substr(equals + 1);
        const auto byte = [&](unsigned max) {
            const auto parsed = number<unsigned>(value, key);
            if (parsed > max) {
                throw std::invalid_argument(std::string(key) + " out of range");
            }
            return static_cast<std::uint8_t>(parsed);
        };
        if (key == "underlay") brush.paint.underlay = byte(174);
        else if (key == "overlay") brush.paint.overlay = byte(255);
        else if (key == "shape") brush.paint.shape = byte(11);
        else if (key == "turn") brush.paint.turn = static_cast<eld::world::QuarterTurn>(byte(3));
        else if (key == "solid") brush.solid = byte(1) != 0;
        else if (key == "strength") brush.strength = number<double>(value, key);
        else if (key == "height_ticks") brush.flattenTicks = number<int>(value, key);
        else if (key == "falloff" && value == "constant") brush.falloff = TerrainFalloff::Constant;
        else if (key == "falloff" && value == "linear") brush.falloff = TerrainFalloff::Linear;
        else if (key == "falloff" && value == "smooth") brush.falloff = TerrainFalloff::Smooth;
        else throw std::invalid_argument("Unknown brush option");
    }
    if (stroke.dabs.empty() || !(brush.strength >= 0 && brush.strength <= 1)) {
        throw std::invalid_argument("Brush needs dabs and strength between zero and one");
    }
    return stroke;
}

void writePreview(std::ostream& out, const TerrainPreview& preview)
{
    out << " cells=" << preview.edit.cells.size() << " corners=" << preview.edit.corners.size();
    for (const auto region : preview.dependencies.nativeRegions) {
        out << " changed_region=" << region;
    }
    // Bounded previews still report total changes. A larger stroke can be
    // inspected tile by tile after applying it.
    const auto writeChanges = [&](const auto& changes, const char* label) {
        for (std::size_t index = 0; index < std::min<std::size_t>(64, changes.size()); ++index) {
            out << label;
            writeLayer(out, changes[index].position);
        }
    };
    writeChanges(preview.edit.cells, " cell=");
    writeChanges(preview.edit.corners, " corner=");
    out << " blocked=" << preview.blocked.size() << " blocked_edges=" << preview.blockedEdges.size()
        << " steep=" << preview.steep.size();
    for (std::size_t index = 0; index < std::min<std::size_t>(64, preview.findings.size()); ++index) {
        const auto& finding = preview.findings[index];
        out << (finding.kind == TerrainFinding::Kind::Error ? " error=" : " warning=")
            << std::quoted(cleanText(finding.message)) << " at=";
        writeLayer(out, finding.position);
    }
}

void editScenery(std::string_view operation, Arguments& args, std::ostream& out, SceneryEditor& editor)
{
    const auto& placements = editor.placements();
    PlacementEdit edit;
    if (operation == "place") {
        const auto definition = args.integer("definition", 0, 65535);
        const auto shape = args.integer("shape", 0, 22);
        const auto turn = args.integer("turn", 0, 3);
        const auto anchor = args.layer();
        if (std::ranges::none_of(editor.catalog(), [&](const auto& entry) {
                return entry.definition == definition && entry.shape == shape;
            })) {
            throw std::invalid_argument("Definition and shape are outside the F9 scenery catalog");
        }
        auto placement = placements.create(static_cast<std::uint16_t>(definition),
                                           static_cast<std::uint8_t>(shape), anchor);
        placement.spawn.rotation = static_cast<std::uint8_t>(turn);
        edit.placements.push_back({std::nullopt, placement});
    } else if (operation == "group") {
        const auto pivot = args.layer();
        auto name = std::string(args.next("group name"));
        std::vector<PlacementId> members;
        while (!args.empty() && members.size() < 128) {
            members.push_back(PlacementId{number<std::uint64_t>(args.next("placement id"), "placement id")});
        }
        if (name.empty() || name.size() > 64 || members.size() < 2) {
            throw std::invalid_argument("A group needs a name up to 64 bytes and at least two placements");
        }
        edit.groups.push_back({std::nullopt, placements.makeGroup(std::move(name), pivot, std::move(members))});
    } else if (operation == "ungroup") {
        const auto id = PlacementGroupId{number<std::uint64_t>(args.next("group id"), "group id")};
        const auto group = placements.groups().find(id);
        if (group == placements.groups().end()) {
            throw std::invalid_argument("Unknown group");
        }
        edit.groups.push_back({group->second, std::nullopt});
    } else if (operation == "remove" || operation == "transform") {
        const auto kind = args.next("placement or group");
        const auto id = number<std::uint64_t>(args.next("id"), "id");
        std::vector<PlacementId> members;
        TerrainLayerPosition pivot;
        if (kind == "group") {
            const auto group = placements.groups().find(PlacementGroupId{id});
            if (group == placements.groups().end()) {
                throw std::invalid_argument("Unknown group");
            }
            members = group->second.members;
            pivot = group->second.pivot;
        } else if (kind == "placement") {
            const auto placement = placements.find(PlacementId{id});
            if (!placement) {
                throw std::invalid_argument("Unknown placement");
            }
            members.push_back(placement->id);
            pivot = WorldSession::anchor(*placement);
        } else {
            throw std::invalid_argument("Expected placement or group");
        }
        if (operation == "transform") {
            const auto target = args.layer();
            const int turns = args.integer("turns", -3, 3);
            edit = placements.transform(members, pivot, target, turns, false);
        } else {
            for (const auto member : members) {
                edit.placements.push_back({placements.find(member), std::nullopt});
            }
        }
    } else {
        throw std::invalid_argument("Unknown scenery operation");
    }

    args.requireEnd();
    const auto message = editor.applyScenery(edit);
    for (const auto& change : edit.placements) {
        if (change.after) {
            writePlacement(out, *change.after, placements);
        }
    }
    for (const auto& change : edit.groups) {
        if (change.after) {
            out << " group=" << static_cast<std::uint64_t>(change.after->id);
        }
    }
    out << " message=" << std::quoted(cleanText(message));
}

std::string_view pathStatus(eld::world::PathStatus status)
{
    using enum eld::world::PathStatus;
    switch (status) {
    case Success: return "success";
    case SameTile: return "same_tile";
    case PlaneMismatch: return "plane_mismatch";
    case RegionMissing: return "region_missing";
    case CrossRegionUnsupported: return "cross_region_unsupported";
    case InvalidRegion: return "invalid_region";
    case NotFound: return "not_found";
    case BrokenParentChain: return "broken_parent_chain";
    }
    return "unknown";
}

} // namespace

AuthoringStdio::AuthoringStdio(std::ostream& output, std::filesystem::path workspace,
                              std::filesystem::path captures)
    : output_(output), workspace_(std::filesystem::absolute(workspace)),
      captures_(std::filesystem::canonical(captures))
{
    if (!std::filesystem::is_directory(captures_)) {
        throw std::invalid_argument("Authoring capture destination must be an existing directory");
    }
}

std::optional<std::string> AuthoringStdio::nextLine()
{
    if (input_.find('\n') == std::string::npos && !eof_) {
        pollfd stdinPoll{STDIN_FILENO, POLLIN, 0};
        const int ready = poll(&stdinPoll, 1, 0);
        if (ready < 0 && errno != EINTR) {
            throw std::runtime_error("Cannot poll authoring stdin");
        }
        if (ready > 0 && (stdinPoll.revents & (POLLERR | POLLNVAL))) {
            throw std::runtime_error("Authoring stdin is unavailable");
        }
        if (ready > 0 && (stdinPoll.revents & (POLLIN | POLLHUP))) {
            char buffer[4096];
            const auto count = read(STDIN_FILENO, buffer, sizeof(buffer));
            if (count < 0 && errno != EINTR && errno != EAGAIN) {
                throw std::runtime_error("Cannot read authoring stdin");
            }
            if (count > 0) {
                input_.append(buffer, static_cast<std::size_t>(count));
            } else if (count == 0) {
                eof_ = true;
            }
        }
    }

    const auto newline = input_.find('\n');
    if (std::min(newline, input_.size()) > LineLimit) {
        throw std::invalid_argument("Authoring request exceeds 8192 bytes");
    }
    if (newline == std::string::npos) {
        if (eof_ && !input_.empty()) {
            throw std::invalid_argument("Authoring request must end in a newline");
        }
        return std::nullopt;
    }
    auto line = input_.substr(0, newline);
    input_.erase(0, newline + 1);
    return line;
}

void AuthoringStdio::reply(const std::string& request, bool ok, const std::string& fields)
{
    output_ << request << (ok ? " ok" : " error") << fields << '\n' << std::flush;
    if (!output_) {
        throw std::runtime_error("Cannot write authoring reply");
    }
}

void AuthoringStdio::process(Client& client, bool& running)
{
    const auto line = nextLine();
    if (!line) {
        running = !eof_;
        return;
    }
    std::istringstream input(*line);
    std::string request;
    std::ostringstream fields;
    fields << std::setprecision(std::numeric_limits<float>::max_digits10);
    try {
        if (!(input >> request) || number<std::uint64_t>(request, "request id") == 0) {
            throw std::invalid_argument("Expected a positive request ID");
        }
        dispatch(client, running, request, input, fields);
    } catch (const std::exception& error) {
        if (request.empty() || !std::ranges::all_of(request, [](char ch) { return ch >= '0' && ch <= '9'; })) {
            request = "0";
        }
        fields.str({});
        fields << " generation=" << client.editor_->placements().generation()
               << " message=" << std::quoted(cleanText(error.what()));
        reply(request, false, fields.str());
        return;
    }
    if (!capture_) {
        fields << " generation=" << client.editor_->placements().generation();
        reply(request, true, fields.str());
    }
}

void AuthoringStdio::dispatch(Client& client, bool& running, const std::string& request,
                              std::istream& input, std::ostream& out)
{
    Arguments args(input);
    const auto command = args.next("command");
    auto& editor = *client.editor_;
    if (command == "status") {
        args.requireEnd();
        out << " mode=" << (editor.active() ? "edit" : "play")
            << " revision=" << std::quoted(editor.revision()) << " player=";
        writeTile(out, client.player_.tile);
        out << " spawn=";
        writeTile(out, client.playtestSpawn_);
        out << " moving=" << client.playerController_.moving()
            << " view_plane=" << client.worldScene_.plane()
            << " undo=" << editor.placements().canUndo() << " redo=" << editor.placements().canRedo();
        auto regions = client.world_.loadedRegionIds();
        std::ranges::sort(regions);
        for (const auto region : regions) {
            out << " region=" << region;
        }
    } else if (command == "reload-sprites") {
        args.requireEnd();
        client.interface_.reloadSprites(client.interfaceRenderer_);
        client.invalidateMinimapMap();
        out << " archive=media";
    } else if (command == "reload-texture") {
        const auto id = static_cast<std::uint16_t>(args.integer("texture ID", 0, 65535));
        args.requireEnd();
        client.textureLibrary_.reload(id);
        client.modelLibrary_.invalidateMaterials();
        client.worldScene_.rebuildRegionMaterials(client.world_, client.sceneOrigin_, client.scene_);
        client.invalidateMinimapMap();
        out << " texture=" << id;
    } else if (command == "inspect") {
        const auto type = args.next("inspection type");
        if (type == "tiles") inspectTiles(args, out, client.world_, editor.placements());
        else if (type == "catalog") inspectCatalog(args, out, editor, client.assets_.floors);
        else if (type == "group") inspectGroup(args, out, editor.placements());
        else throw std::invalid_argument("Unknown inspection type");
    } else if (command == "mode") {
        const auto mode = args.next("edit or play");
        args.requireEnd();
        if (mode != "edit" && mode != "play") {
            throw std::invalid_argument("Expected edit or play");
        }
        if ((mode == "edit") != editor.active()) {
            editor.setActive(mode == "edit");
            client.onEditorModeChanged();
        }
        out << " mode=" << mode;
    } else if (command == "camera") {
        const auto mode = args.next("pose or follow");
        if (mode == "pose") {
            const auto readComponent = [&](std::string_view name) { return number<float>(args.next(name), name); };
            const CameraPose pose{{readComponent("camera x"), readComponent("camera y"), readComponent("camera z")},
                                  readComponent("heading"), readComponent("pitch")};
            args.requireEnd();
            const auto [x, y, z] = pose.position;
            if (!(x >= 0 && x < MapSize && y >= 0 && y < MapSize && std::abs(z) <= MapSize &&
                  pose.heading >= 0 && pose.heading < 360 && std::abs(pose.pitch) < 90)) {
                throw std::invalid_argument("Camera pose out of range");
            }
            cameraPose_ = pose;
        } else if (mode == "follow") {
            args.requireEnd();
            cameraPose_.reset();
            client.cameraController_.resumeFollow();
        } else {
            throw std::invalid_argument("Expected camera pose or follow");
        }
    } else if (command == "capture") {
        const auto name = args.next("capture name");
        args.requireEnd();
        if (name.empty() || name.size() > 64 || !std::ranges::all_of(name, [](char ch) {
                return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') ||
                       (ch >= 'A' && ch <= 'Z') || ch == '_' || ch == '-';
            })) {
            throw std::invalid_argument("Capture name must use letters, digits, '_' or '-'");
        }
        const auto path = captures_ / (std::string(name) + ".ppm");
        if (std::filesystem::symlink_status(path).type() != std::filesystem::file_type::not_found) {
            throw std::invalid_argument("Capture already exists");
        }
        capture_ = Capture{request, path};
    } else if (command == "walk") {
        if (editor.active()) {
            throw std::invalid_argument("Switch to play mode before walking");
        }
        const auto tile = args.layer();
        args.requireEnd();
        const auto walk = client.walkOfflineTo({tile.x, tile.y, tile.sourcePlane});
        out << " path=" << pathStatus(walk.path.status) << " steps=" << walk.path.steps;
    } else if (command == "quit") {
        args.requireEnd();
        running = false;
    } else {
        if (!editor.active()) {
            throw std::invalid_argument("Switch to edit mode before authoring");
        }
        if (command == "view") {
            const auto plane = args.integer("view plane", 0, 3);
            args.requireEnd();
            client.worldScene_.setPlane(plane, client.world_, client.sceneOrigin_, client.scene_);
            out << " view_plane=" << plane;
        } else if (command == "undo" || command == "redo") {
            args.checkGeneration(editor.placements().generation());
            args.requireEnd();
            editor.stepHistory(command == "redo");
        } else if (command == "save") {
            args.checkGeneration(editor.placements().generation());
            args.requireEnd();
            const auto revision = editor.saveRevision();
            out << " revision=" << std::quoted(revision)
                << " cache=" << std::quoted(cleanText((workspace_ / revision / "cache").string()));
        } else if (command == "preview" || command == "apply") {
            args.checkGeneration(editor.placements().generation());
            const auto operation = args.next("edit operation");
            if (operation == "brush") {
                auto stroke = parseBrush(args, editor.placements().generation());
                for (const auto& dab : stroke.dabs) {
                    if (!(dab.x >= 0 && dab.x < MapSize && dab.y >= 0 && dab.y < MapSize) ||
                        !client.world_.regionAt({static_cast<int>(dab.x), static_cast<int>(dab.y), 0})) {
                        throw std::invalid_argument("Brush dab is outside loaded terrain");
                    }
                }
                auto preview = editor.previewStroke(stroke);
                writePreview(out, preview);
                if (command == "apply") {
                    editor.applyStroke(std::move(preview));
                }
            } else if (command == "apply") {
                editScenery(operation, args, out, editor);
            } else {
                throw std::invalid_argument("Only terrain brushes support preview");
            }
        } else {
            throw std::invalid_argument("Unknown authoring command");
        }
    }
}

void AuthoringStdio::positionCamera(Client& client) const
{
    if (cameraPose_) {
        const auto [x, y, z] = cameraPose_->position;
        auto& camera = client.scene_.camera;
        // Absolute east/north/up into the scene's east/up/south axes.
        camera.position = {x - client.sceneOrigin_.x, z, client.sceneOrigin_.y - y};
        camera.rotation = {cameraPose_->pitch * DegreesToRadians, -cameraPose_->heading * DegreesToRadians, 0};
    }
}

void AuthoringStdio::captureFrame(const Client& client)
{
    const auto capture = std::move(*capture_);
    capture_.reset();
    std::ostringstream fields;
    fields << std::setprecision(std::numeric_limits<float>::max_digits10)
           << " generation=" << client.editor_->placements().generation();
    try {
        const auto pixels = client.interfaceRenderer_.readWorldRgb();
        const auto& camera = client.scene_.camera;
        const auto width = camera.viewportWidth;
        const auto height = camera.viewportHeight;
        const auto rowSize = std::streamsize(width) * 3;
        std::ofstream file(capture.path, std::ios::binary);
        file << "P6\n" << width << ' ' << height << "\n255\n";
        for (auto row = height; row > 0; --row) {
            file.write(reinterpret_cast<const char*>(pixels.data() + (row - 1) * rowSize), rowSize);
        }
        file.close();
        if (!file) {
            throw std::runtime_error("Could not write capture");
        }
        float heading = std::fmod(-camera.rotation.y / DegreesToRadians, 360.0f);
        if (heading < 0) {
            heading += 360.0f;
        }
        using Preset = eld::render::opengl::OpenGLRenderer::WorldPreset;
        fields << " path=" << std::quoted(cleanText(capture.path.string()))
               << " width=" << width << " height=" << height
               << " camera=" << camera.position.x + client.sceneOrigin_.x << ','
               << client.sceneOrigin_.y - camera.position.z << ',' << camera.position.y << ','
               << heading << ',' << camera.rotation.x / DegreesToRadians
               << " view_plane=" << client.worldScene_.plane()
               << " preset=" << (client.worldPreset_ == Preset::Classic ? "classic" : "enhanced_classic");
    } catch (const std::exception& error) {
        fields << " message=" << std::quoted(cleanText(error.what()));
        reply(capture.request, false, fields.str());
        return;
    }
    reply(capture.request, true, fields.str());
}

} // namespace eld::client
