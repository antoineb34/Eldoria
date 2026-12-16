#include "FrameCommands.h"

#include <iostream>
#include <utility>

#include <nlohmann/json.hpp>

#include "animation/FrameEncoder.h"
#include "animation/FrameSession.h"
#include "animation/FrameStore.h"
#include "command/CommandExecutor.h"
#include "command/CommandReader.h"
#include "command/CommandWriter.h"
#include "session/Validation.h"

namespace {

using nlohmann::json;
using namespace eld::forge;
using namespace eld::forge::animation;
using eld::assets::animation::FrameEncoder;
using eld::assets::animation::FrameStore;

json inspect(const eld::assets::animation::FrameSet& draft) {
    json frames = json::array();
    for (const auto& frame : draft.frames) {
        json transforms = json::array();
        for (const auto& transform : frame.transforms) {
            transforms.push_back({{"slot", transform.slot}, {"components", {transform.x, transform.y, transform.z}}});
        }
        frames.push_back({{"id", frame.id}, {"delay", frame.delay}, {"transforms", std::move(transforms)}});
    }
    json slots = json::array();
    for (const auto& slot : draft.skeleton.slots) {
        slots.push_back({{"transform_type", static_cast<std::uint8_t>(slot.type)}, {"groups", slot.groups}});
    }
    return {{"slots", std::move(slots)}, {"frames", std::move(frames)}};
}

}

int runFrameCommands(const std::filesystem::path& cachePath, std::string_view action,
    CommandSequence sequence, std::span<char*> arguments) {
    while (!arguments.empty() && std::string_view(arguments.front()) == "--append") {
        if (arguments.size() < 2) {
            throw ForgeError(ErrorKind::Recipe, "--append needs a recipe path");
        }
        sequence.append(CommandReader{}.load(arguments[1]));
        arguments = arguments.subspan(2);
    }
    if (action == "canonicalize" && arguments.size() == 1) {
        CommandWriter{}.save(arguments.front(), sequence);
        return 0;
    }
    if (!arguments.empty() || (action != "inspect" && action != "validate" && action != "commit")) {
        throw ForgeError(ErrorKind::Recipe, "Frame set recipes support inspect, validate, canonicalize and commit");
    }

    const eld::cache::Cache cache(cachePath);
    const FrameStore frames(cache);
    const auto target = std::get<FrameTarget>(sequence.target);
    FrameSession session(frames, target);
    CommandExecutor{}.execute(session, sequence);
    if (action == "inspect") {
        std::cout << inspect(session.draft()).dump(2) << '\n';
    } else if (action == "validate") {
        const auto bytes = FrameEncoder{}.encode(session.draft());
        std::cout << json{{"valid", true}, {"native_bytes", bytes.size()}}.dump() << '\n';
    } else {
        const auto id = session.commit(cache);
        std::cout << json{{"file_id", id}}.dump() << '\n';
    }
    return 0;
}
