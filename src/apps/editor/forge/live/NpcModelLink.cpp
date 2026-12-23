#include "live/NpcModelLink.h"

#include <algorithm>
#include <string_view>
#include <nlohmann/json.hpp>

#include "session/Validation.h"

namespace eld::forge::live {
using Json = nlohmann::json;

NpcModelLink NpcModelLink::read(const Json& args, std::uint64_t revision) {
    static constexpr std::string_view fields[] = {"id","part","slot","model","project_revision",
        "scope","pose_id","sequence","frame","capture","face","x","y","commands"};
    for (const auto& [key,value] : args.items())
        if (std::ranges::find(fields,key) == std::end(fields))
            throw ForgeError(ErrorKind::Recipe,"Unknown NPC model argument " + key);
    if (!args.at("project_revision").is_number_unsigned() || args.at("project_revision") != revision)
        throw ForgeError(ErrorKind::Conflict,"Project changed. Inspect the NPC again before editing.");
    const auto part = args.value("part","body");
    if (part != "body" && part != "head")
        throw ForgeError(ErrorKind::Recipe,"Expected NPC part body or head");
    const auto scope = args.value("scope","private");
    if (scope != "private" && scope != "shared")
        throw ForgeError(ErrorKind::Recipe,"Expected NPC model scope private or shared");
    if ((args.contains("x") || args.contains("y") || args.contains("sequence") || args.contains("frame")) &&
        !args.contains("pose_id"))
        throw ForgeError(ErrorKind::Recipe,"Supply the pose_id from the inspected NPC for pose-dependent edits");
    const auto index = [&](const char* key) {
        const auto& value = args.at(key);
        if (!value.is_number_unsigned() || value > 65535)
            throw ForgeError(ErrorKind::Recipe,std::string("Invalid NPC model field ") + key);
        return value.get<std::uint16_t>();
    };
    return {index("id"),part == "head",index("slot"),index("model")};
}

DefinitionTarget NpcModelLink::target() const { return {DefinitionFamily::Npc,npc,{}}; }

bool NpcModelLink::sameSlot(const NpcModelLink& other) const {
    return npc == other.npc && head == other.head && slot == other.slot;
}

void NpcModelLink::check(const eld::npc::NpcDefinition& definition) const {
    const auto& list = head ? definition.headModelIds : definition.modelIds;
    if (slot >= list.size() || list[slot] != model)
        throw ForgeError(ErrorKind::Conflict,"NPC model reference changed. Inspect the component again.");
}

Json NpcModelLink::describe(bool active) const {
    return {{"id",npc},{"part",head ? "head" : "body"},{"slot",slot},{"model",model},
            {"scope","private"},{"active",active}};
}

Json linkNpcModels(const eld::npc::NpcDefinition& definition, const NpcLinks& links) {
    auto fields = Json::object();
    for (const auto& [draft,link] : links) {
        link.check(definition);
        const auto key = link.head ? "headModelIds" : "modelIds";
        if (!fields.contains(key)) fields[key] = link.head ? definition.headModelIds : definition.modelIds;
        auto& value = fields.at(key).at(link.slot);
        if (value.is_object()) throw ForgeError(ErrorKind::Conflict,"Multiple edits to the same NPC component");
        value = {{"ref",draft},{"kind","model"}};
    }
    return {{"type","definition.set"},{"fields",std::move(fields)}};
}

}
