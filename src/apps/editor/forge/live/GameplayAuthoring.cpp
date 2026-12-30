#include "live/GameplayAuthoring.h"
#include "manifest/NpcContent.h"
#include "rules/ItemRules.h"
#include "rules/NpcRules.h"
#include "assets/model/ModelStore.h"
#include "definition/npc/NpcStore.h"
#include "definition/item/ItemStore.h"
#include "definition/sequence/SequenceStore.h"
#include "session/Validation.h"
#include <algorithm>
#include <set>
#include <tuple>

namespace eld::forge::live {
namespace {
using namespace manifest;
namespace fs = std::filesystem;
constexpr std::size_t HistoryLimit = 64;

[[noreturn]] void reject(ErrorKind kind, const std::string& message) { throw ForgeError(kind, message); }

std::string identity(const Json& request, const char* field) {
    auto value = request.at(field).get<std::string>();
    if (value.empty() || value.size() > 64 ||
        value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::string::npos)
        reject(ErrorKind::Recipe, std::string("Invalid ") + field);
    return value;
}
std::string key(const Json& request) { return identity(request, "world") + "/" + identity(request, "profile"); }

void fieldsOnly(const Json& value, std::initializer_list<std::string_view> allowed) {
    if (!value.is_object()) reject(ErrorKind::Recipe, "Expected a JSON object");
    for (const auto& [name, unused] : value.items())
        if (std::find(allowed.begin(), allowed.end(), name) == allowed.end())
            reject(ErrorKind::Recipe, "Unknown gameplay field " + name);
}

fs::path contentFile(const fs::path& root, const Json& name) {
    const fs::path relative = name.get<std::string>();
    if (relative.empty() || relative.is_absolute()) reject(ErrorKind::Target, "Invalid relative project file");
    const auto resolved = fs::canonical(root / relative);
    const auto child = resolved.lexically_relative(root);
    if (child.empty() || *child.begin() == ".." || !fs::is_regular_file(resolved) ||
        fs::file_size(resolved) > 1024*1024)
        reject(ErrorKind::Target, "Project content file is outside the permitted directory or too large");
    return resolved;
}
Json source(const fs::path& project, const Json& request) {
    if (project.empty()) reject(ErrorKind::Target, "Gameplay authoring requires a configured project directory");
    const auto root = fs::canonical(project);
    const auto world = readJson(contentFile(root, "worlds/" + identity(request,"world") + ".json"));
    version(world);
    const auto& profile = world.at("profiles").at(identity(request,"profile"));
    return {{"rules", readJson(contentFile(root, profile.at("gameplay")))},
            {"appearance", readJson(contentFile(root, profile.at("appearance"))) }};
}
Json& rows(Json& object, const char* field) {
    if (!object.contains(field)) object[field] = Json::array();
    auto& result = object.at(field);
    if (!result.is_array()) reject(ErrorKind::Recipe, std::string(field) + " must be an array");
    return result;
}

using ItemId = std::uint32_t;
using ItemRules = std::map<ItemId, game::ItemDefinition>;

const Json& entries(const Json& object, const char* field) {
    static const Json empty = Json::array();
    if (!object.contains(field)) return empty;
    if (!object.at(field).is_array()) reject(ErrorKind::Recipe, std::string(field) + " must be an array");
    return object.at(field);
}

ItemId primaryWeapon(const Json& appearance) {
    return appearance.contains("melee") ? number<ItemId>(appearance.at("melee"), "weapon") : 0;
}

// Validate the resulting pair, so creating an item and using it as loot or
// starter gear can be one reversible edit, in either order.
ItemRules validateItems(const Json& rules, const Json& appearance, const cache::Cache& cache) {
    ItemRules items;
    for (const auto& row : entries(rules, "items")) {
        const auto id = number<ItemId>(row, "id");
        const auto limit = number<std::uint32_t>(row, "stack_limit", 1);
        if (!id || !limit || !items.emplace(id, game::ItemDefinition{game::ItemId{id}, limit}).second)
            reject(ErrorKind::Compilation, "Invalid or duplicate gameplay item " + std::to_string(id));
    }
    const auto requireItem = [&](ItemId id, std::string_view usage) -> const game::ItemDefinition& {
        const auto found = items.find(id);
        if (found == items.end())
            reject(ErrorKind::Compilation, std::string(usage) + " references missing gameplay item " + std::to_string(id));
        return found->second;
    };
    const auto primary = primaryWeapon(appearance);
    std::set<ItemId> weapons;
    for (const auto& row : entries(rules, "equipment")) {
        const auto id = number<ItemId>(row, "item");
        const auto level = number<std::uint8_t>(row, "required_attack");
        const auto ticks = number<std::uint16_t>(row, "attack_ticks");
        for (const auto key : {"stab_attack", "melee_strength", "crush_defence"})
            (void)number<std::int16_t>(row, key, 0);
        if (!primary) reject(ErrorKind::Compilation, "Choose a melee profile to configure weapons");
        if (requireItem(id, "Equipment").stackLimit != 1 || !weapons.insert(id).second)
            reject(ErrorKind::Compilation, "Weapon must be unique and non-stackable: " + std::to_string(id));
        // The live server converts each classic tick into two running steps.
        if (!level || level > 99 || !ticks || ticks > 32767)
            reject(ErrorKind::Compilation, "Weapon requires Attack level 1–99 and attack_ticks 1–32767");
    }
    if (appearance.contains("melee") && !weapons.contains(primary))
        reject(ErrorKind::Compilation, "Keep weapon stats on the primary melee item");

    const item::ItemStore nativeItems(cache);
    const assets::model::ModelStore models(cache);
    const sequence::SequenceStore sequences(cache);
    std::set<ItemId> bound;
    for (const auto& row : entries(appearance, "items")) {
        const auto id = number<ItemId>(row, "id");
        requireItem(id, "Appearance");
        const auto native = number<std::uint16_t>(row, "native");
        const auto item = nativeItems.find(native);
        if (!bound.insert(id).second || !item)
            reject(ErrorKind::Compilation, "Missing or duplicate committed item binding for gameplay item " + std::to_string(id));
        for (const auto field : {"ground_model", "woodcutting_tool"})
            if (row.contains(field) && !row.at(field).is_boolean())
                reject(ErrorKind::Recipe, std::string(field) + " must be a boolean");
        if ((row.value("ground_model", false) || weapons.contains(id)) &&
            (!item->inventoryModelId || !models.contains(*item->inventoryModelId)))
            reject(ErrorKind::Compilation, "Native item " + std::to_string(native) + " needs a committed inventory model");
        if (!weapons.contains(id)) {
            if (row.contains("attack"))
                reject(ErrorKind::Compilation, "Attack sequence requires weapon stats");
            continue;
        }
        const auto& binding = id == primary ? appearance.at("melee") : row;
        const auto sequence = number<std::uint16_t>(binding, "attack");
        if (id == primary && row.contains("attack") && number<std::uint16_t>(row, "attack") != sequence)
            reject(ErrorKind::Compilation, "Conflicting attack sequences for the primary weapon");
        if (!sequences.contains(sequence))
            reject(ErrorKind::Compilation, "Missing committed weapon attack sequence " + std::to_string(sequence));
        if (item->stackable || !item->maleModelIds.front())
            reject(ErrorKind::Compilation, "Native weapon " + std::to_string(native) + " must be non-stackable and have a male worn model");
        if (item->wearPosition && *item->wearPosition != eld::item::ItemWearPosition::RightHand)
            reject(ErrorKind::Compilation, "Native item " + std::to_string(native) + " declares a different equipment slot");
        for (const auto& parts : {item->maleModelIds, item->femaleModelIds})
            for (const auto model : parts)
                if (model && !models.contains(*model))
                    reject(ErrorKind::Compilation, "Missing committed worn model " + std::to_string(*model));
    }
    if (bound.size() != items.size())
        reject(ErrorKind::Compilation, "Every gameplay item requires one native appearance");

    // A stackable item occupies one slot, even across multiple starter rows.
    std::map<ItemId, std::uint64_t> totals;
    std::uint64_t slots = 0;
    for (const auto& row : entries(rules, "starting_items")) {
        const auto id = number<ItemId>(row, "item");
        const auto& item = requireItem(id, "Starting inventory");
        const auto quantity = number<std::uint32_t>(row, "quantity");
        auto& total = totals[id];
        slots += item.stackLimit == 1 ? quantity : (total == 0 ? 1 : 0);
        total += quantity;
        if (!quantity || (item.stackLimit > 1 && total > item.stackLimit) || slots > game::InventorySlotCount)
            reject(ErrorKind::Compilation, "Starting inventory exceeds a stack or the 28 available slots, or has zero quantity");
    }
    for (const auto& row : entries(rules, "axes"))
        requireItem(number<ItemId>(row, "item"), "Woodcutting axe");
    for (const auto key : {"trees", "rocks"})
        for (const auto& row : entries(rules, key)) {
            const auto& product = row.at("product");
            const auto& item = requireItem(number<ItemId>(product, "item"), key);
            if (!game::fitsEmptyInventory(item, number<std::uint32_t>(product, "quantity")))
                reject(ErrorKind::Compilation, std::string(key) + " product does not fit in inventory");
        }
    if (rules.contains("pickaxe")) requireItem(number<ItemId>(rules.at("pickaxe"), "item"), "Pickaxe");
    if (rules.contains("firemaking"))
        for (const auto key : {"tinderbox", "logs", "ashes"})
            requireItem(number<ItemId>(rules.at("firemaking"), key), "Firemaking");
    if (appearance.contains("skilling"))
        for (const auto key : {"mining_tool", "ignition_tool", "fuel_item"})
            requireItem(number<ItemId>(appearance.at("skilling"), key), "Skilling");
    return items;
}

void validate(const Json& pair, const cache::Cache& cache) {
    const auto& rules = pair.at("rules");
    const auto& appearance = pair.at("appearance");
    version(rules); version(appearance);
    const auto items = validateItems(rules, appearance, cache);
    std::set<std::uint32_t> ids, visuals;
    for (const auto& npc : array<game::NpcDefinition>(rules, "npcs", readNpcRule)) {
        auto id = static_cast<std::uint32_t>(npc.id);
        if (!game::validNpcRule(npc) || !ids.insert(id).second)
            reject(ErrorKind::Compilation,"Invalid or duplicate NPC rule " + std::to_string(id));
        if (npc.loot) {
            const auto it = items.find(static_cast<ItemId>(npc.loot->item));
            if (it == items.end() || !game::fitsEmptyInventory(it->second,npc.loot->quantity) ||
                (rules.contains("ground_items") && number<std::uint32_t>(rules.at("ground_items"),"maximum_piles",1)==0))
                reject(ErrorKind::Compilation,"Invalid loot for NPC " + std::to_string(id));
        }
    }
    const npc::NpcStore npcs(cache);
    const sequence::SequenceStore sequences(cache);
    for (const auto& visual : array<NpcAppearance>(appearance,"npcs",readNpcAppearance)) {
        if (!ids.contains(visual.npc) || !visuals.insert(visual.npc).second || !npcs.contains(visual.nativeNpc))
            reject(ErrorKind::Compilation,"Missing or invalid native binding for NPC " + std::to_string(visual.npc));
        for (const auto animation : {visual.attack,visual.block,visual.death})
            if (animation && !sequences.contains(*animation))
                reject(ErrorKind::Compilation,"Missing committed native sequence " + std::to_string(*animation));
    }
    if (ids != visuals) reject(ErrorKind::Compilation,"Every NPC requires exactly one appearance binding");
    std::set<std::tuple<int,int,int>> tiles;
    for (const auto& spawn : array<game::NpcSpawn>(rules,"npc_spawns",readNpcSpawn)) {
        if (!ids.contains(static_cast<std::uint32_t>(spawn.definition)) ||
            !tiles.emplace(spawn.home.x,spawn.home.y,spawn.home.plane).second)
            reject(ErrorKind::Compilation,"Unknown NPC or duplicate spawn tile");
    }
}
void upsert(Json& array, Json value, std::string_view key = "id") {
    const auto id = number<std::uint32_t>(value,key);
    const auto it = std::find_if(array.begin(),array.end(),[&](const auto& row){return number<std::uint32_t>(row,key)==id;});
    if (it == array.end()) array.push_back(std::move(value));
    else *it = std::move(value);
}
void eraseRows(Json& doc, const char* collection, std::string_view key, ItemId id) {
    if (!doc.contains(collection)) return;
    auto& list = rows(doc, collection);
    const auto end = std::remove_if(list.begin(), list.end(), [&](const auto& row) {
        return number<ItemId>(row, key) == id;
    });
    list.erase(end, list.end());
}

void editItem(Json& rules, Json& appearance, const Json& command) {
    fieldsOnly(command, {"type", "rule", "appearance", "equipment"});
    auto rule = command.at("rule"), visual = command.at("appearance");
    fieldsOnly(rule, {"id", "stack_limit"});
    fieldsOnly(visual, {"id", "native", "ground_model", "woodcutting_tool"});
    const auto id = number<ItemId>(rule, "id");
    if (!id || id != number<ItemId>(visual, "id"))
        reject(ErrorKind::Recipe, "Item rule and appearance must have the same positive gameplay ID");
    auto& bindings = rows(appearance, "items");
    const auto previous = std::find_if(bindings.begin(), bindings.end(), [id](const Json& row) {
        return number<ItemId>(row, "id") == id;
    });
    const bool tool = previous != bindings.end() && previous->value("woodcutting_tool", false);
    if (visual.contains("woodcutting_tool") && visual.at("woodcutting_tool") != tool)
        reject(ErrorKind::Recipe, "Item edits must preserve the woodcutting tool binding");
    if (tool) visual["woodcutting_tool"] = true;
    if (command.contains("equipment")) {
        auto weapon = command.at("equipment");
        fieldsOnly(weapon, {"required_attack", "stab_attack", "melee_strength", "crush_defence", "attack_ticks", "attack"});
        if (!primaryWeapon(appearance)) reject(ErrorKind::Compilation, "Choose a melee profile to add weapons");
        const auto attack = number<std::uint16_t>(weapon, "attack");
        if (id == primaryWeapon(appearance)) appearance.at("melee")["attack"] = attack;
        else visual["attack"] = attack;
        weapon.erase("attack");
        weapon["item"] = id;
        upsert(rows(rules, "equipment"), std::move(weapon), "item");
    } else {
        eraseRows(rules, "equipment", "item", id);
    }
    upsert(rows(rules, "items"), std::move(rule));
    upsert(bindings, std::move(visual));
}

void setStarter(Json& rules, const Json& command) {
    fieldsOnly(command, {"type", "item", "quantity"});
    const auto id = number<ItemId>(command, "item");
    const auto quantity = number<std::uint32_t>(command, "quantity");
    if (!id) reject(ErrorKind::Recipe, "Expected a positive starter item ID");
    // Retain the first occurrence's slot in the ordered starter list.
    auto& list = rows(rules, "starting_items");
    bool found = false;
    for (auto it = list.begin(); it != list.end();) {
        if (number<ItemId>(*it, "item") != id) { ++it; continue; }
        if (found || !quantity) it = list.erase(it);
        else { (*it)["quantity"] = quantity; ++it; }
        found = true;
    }
    if (!found && quantity) list.push_back({{"item", id}, {"quantity", quantity}});
    if (!found && !quantity) reject(ErrorKind::Target, "Item is absent from the starting inventory");
}

void edit(Json& pair, const Json& command) {
    auto& rules = pair.at("rules");
    auto& appearance = pair.at("appearance");
    const auto type = command.at("type").get<std::string>();
    if (type == "item.upsert") {
        editItem(rules, appearance, command);
    } else if (type == "item.remove") {
        fieldsOnly(command, {"type", "id"});
        const auto id = number<ItemId>(command, "id");
        const auto count = entries(rules, "items").size();
        eraseRows(rules, "items", "id", id);
        if (count == entries(rules, "items").size()) reject(ErrorKind::Target, "Unknown gameplay item");
        eraseRows(appearance, "items", "id", id);
        eraseRows(rules, "equipment", "item", id);
    } else if (type == "starter.set") {
        setStarter(rules, command);
    } else if (type == "npc.loot") {
        fieldsOnly(command, {"type", "npc", "loot"});
        const auto id = number<std::uint32_t>(command, "npc");
        auto& npcs = rows(rules, "npcs");
        auto npc = std::find_if(npcs.begin(), npcs.end(), [id](const Json& row) {
            return number<std::uint32_t>(row, "id") == id;
        });
        if (npc == npcs.end()) reject(ErrorKind::Target, "Unknown gameplay NPC");
        const auto& loot = command.at("loot");
        if (loot.is_null()) npc->erase("loot");
        else {
            fieldsOnly(loot, {"item", "quantity"});
            (*npc)["loot"] = loot;
        }
    } else if (type == "npc.upsert") {
        fieldsOnly(command,{"type","rule","appearance"});
        auto rule = command.at("rule"), visual = command.at("appearance");
        fieldsOnly(rule,{"id","health","defence_level","stab_defence","attack_roll","max_hit","attack_ticks","retaliation_ticks","leash","wander_radius","wander_ticks","death_ticks","respawn_ticks","loot"});
        fieldsOnly(visual,{"id","native","attack","block","death"});
        if (rule.contains("loot")) fieldsOnly(rule.at("loot"),{"item","quantity"});
        if (number<std::uint32_t>(rule,"id") != number<std::uint32_t>(visual,"id"))
            reject(ErrorKind::Recipe,"Rule and appearance must have the same gameplay ID");
        upsert(rows(rules,"npcs"),std::move(rule));
        upsert(rows(appearance,"npcs"),std::move(visual));
    } else if (type == "npc.remove") {
        fieldsOnly(command,{"type","id"});
        const auto id = number<std::uint32_t>(command,"id");
        auto& definitions = rows(rules,"npcs");
        auto& bindings = rows(appearance,"npcs");
        bool found = false;
        for (auto* set : {&definitions,&bindings})
            for (auto it=set->begin(); it!=set->end();)
                if (number<std::uint32_t>(*it,"id")==id) { it=set->erase(it); found=true; } else ++it;
        if (!found) reject(ErrorKind::Target,"Unknown gameplay NPC");
    } else if (type == "spawn.add" || type == "spawn.remove" ||
               type == "spawn.move" || type == "spawn.duplicate" || type == "spawn.face") {
        if (type == "spawn.add" || type == "spawn.face")
            fieldsOnly(command,{"type","npc","tile","facing"});
        else if (type == "spawn.move" || type == "spawn.duplicate")
            fieldsOnly(command,{"type","npc","tile","destination"});
        else fieldsOnly(command,{"type","npc","tile"});
        const auto target = readNpcSpawn(command);
        auto& spawns = rows(rules,"npc_spawns");
        const auto it = std::find_if(spawns.begin(),spawns.end(),[&](const auto& row){
            const auto other = readNpcSpawn(row); return other.home == target.home && other.definition == target.definition;
        });
        if (type == "spawn.add") {
            if (it != spawns.end()) reject(ErrorKind::Conflict,"Spawn already exists");
            Json row={{"npc",command.at("npc")},{"tile",command.at("tile")}};
            if (command.contains("facing")) row["facing"]=command.at("facing");
            spawns.push_back(std::move(row));
        } else {
            if (it == spawns.end()) reject(ErrorKind::Target,"Spawn is absent");
            if (type == "spawn.remove") spawns.erase(it);
            else if (type == "spawn.face") {
                it->operator[]("facing")=command.at("facing");
            } else {
                const auto destination=tile(command.at("destination"));
                if (destination==target.home) reject(ErrorKind::Conflict,"Choose a different destination tile");
                auto row=*it;
                row["tile"]=command.at("destination");
                if (type=="spawn.move") *it=std::move(row);
                else spawns.push_back(std::move(row));
            }
        }
    } else reject(ErrorKind::Recipe,"Unknown gameplay command " + type);
}
} // namespace

GameplayAuthoring::Json GameplayAuthoring::summary(const Document& doc) {
    return {{"ok",true},{"owner",doc.owner},{"revision",doc.revision},{"gameplay_commit_revision",doc.commitRevision},
            {"dirty",doc.history.at(doc.cursor)!=doc.committed},{"can_undo",doc.cursor!=0},
            {"can_redo",doc.cursor+1<doc.history.size()},{"runtime_validation_required",true}};
}
GameplayAuthoring::Json GameplayAuthoring::profiles(const fs::path& project, const Json& request) const {
    if (project.empty()) reject(ErrorKind::Target,"Gameplay authoring requires a configured project directory");
    const auto world = identity(request,"world");
    const auto root = fs::canonical(project);
    const auto manifest = readJson(contentFile(root,"worlds/" + world + ".json"));
    version(manifest);
    const auto& profiles = manifest.at("profiles");
    if (!profiles.is_object()) reject(ErrorKind::Recipe,"World profiles must be an object");
    Json result=Json::array();
    for (const auto& [name,value] : profiles.items()) {
        identity(Json{{"profile",name}},"profile");
        result.push_back({{"profile",name},{"open",documents_.contains(world+"/"+name)}});
    }
    return {{"ok",true},{"world",world},{"profiles",std::move(result)}};
}
GameplayAuthoring::Json GameplayAuthoring::status() const {
    Json result=Json::object();
    for (const auto& [name,doc] : documents_) result[name]=summary(doc);
    return result;
}
GameplayAuthoring::Json GameplayAuthoring::inspect(const Json& request) const {
    const auto it = documents_.find(key(request));
    if (it == documents_.end()) return {{"ok",true},{"open",false}};
    auto result=summary(it->second);
    result["open"]=true;
    result["working"]=it->second.history.at(it->second.cursor);
    result["committed"]=it->second.committed;
    return result;
}
GameplayAuthoring::Json GameplayAuthoring::change(const std::string& agent, const std::string& editor,
        const fs::path& project, const cache::Cache& committedCache, const Json& request, const Json* replay) {
    fieldsOnly(request,{"op","id","action","world","profile","revision","commands","assignee"});
    const auto name = key(request);
    const auto action = request.at("action").get<std::string>();
    const auto found = documents_.find(name);
    if ((action != "apply" && request.contains("commands")) ||
        (action != "take_over" && request.contains("assignee")) ||
        (action == "open" && request.contains("revision")))
        reject(ErrorKind::Recipe,"Unexpected argument for gameplay action " + action);
    if (action == "open") {
        if (found != documents_.end()) reject(ErrorKind::Conflict,"Gameplay profile already open; inspect it");
        if (documents_.size() >= 16) reject(ErrorKind::Conflict,"Gameplay profile limit reached");
        auto base = replay ? replay->at("base") : source(project,request);
        validate(base,committedCache);
        Document doc{agent,0,0,base,{base},0};
        auto result=summary(doc);
        result["base"]=std::move(base); // journal pins the original manifests
        documents_.emplace(name,std::move(doc));
        return result;
    }
    if (found == documents_.end()) reject(ErrorKind::Target,"Open the gameplay profile first");
    auto candidate = found->second;
    if (number<std::uint64_t>(request,"revision") != candidate.revision)
        reject(ErrorKind::Conflict,"Gameplay profile revision changed");
    if (action == "take_over") {
        if (agent != editor && agent != candidate.owner) reject(ErrorKind::Conflict,"Only the owner or local editor can transfer a gameplay profile");
        const auto destination=request.value("assignee",agent);
        if (agent != editor && destination == agent) reject(ErrorKind::Conflict,"Only the local editor can take over a gameplay profile");
        candidate.owner=destination;
    } else {
        if (agent != candidate.owner) reject(ErrorKind::Conflict,"Gameplay profile is owned by " + candidate.owner);
        if (action == "apply") {
            const auto& commands = request.at("commands");
            if (!commands.is_array() || commands.empty() || commands.size()>128)
                reject(ErrorKind::Recipe,"Expected 1–128 gameplay commands");
            auto next = candidate.history.at(candidate.cursor);
            for (const auto& command : commands) edit(next,command);
            validate(next,committedCache);
            candidate.history.resize(candidate.cursor+1);
            if (candidate.history.size() >= HistoryLimit) reject(ErrorKind::Conflict,"Commit or revert before adding more history");
            candidate.history.push_back(std::move(next)); ++candidate.cursor;
        } else if (action=="undo") {
            if (!candidate.cursor) reject(ErrorKind::Conflict,"Nothing to undo");
            --candidate.cursor;
        } else if (action=="redo") {
            if (candidate.cursor+1>=candidate.history.size()) reject(ErrorKind::Conflict,"Nothing to redo");
            ++candidate.cursor;
        } else if (action=="commit" || action=="revert") {
            if (action=="commit") {
                validate(candidate.history.at(candidate.cursor),committedCache);
                candidate.committed=candidate.history.at(candidate.cursor);
                ++candidate.commitRevision;
            }
            candidate.history={candidate.committed}; candidate.cursor=0;
        } else reject(ErrorKind::Recipe,"Unknown gameplay action " + action);
    }
    ++candidate.revision;
    auto result=summary(candidate);
    found->second=std::move(candidate);
    return result;
}
}
