#include "play/PlaytestProject.h"
#include "apps/content/ContentJson.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using eld::app::content::Json;
using eld::app::content::readJson;
using eld::elforge::freezePlaytestProject;
using eld::elforge::playtestProfiles;

void check(bool passed, const char* message) {
    if (!passed) throw std::runtime_error(message);
}

template<class F>
void rejects(F operation) {
    try { operation(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error("Invalid playtest request was accepted");
}

void exercise(const fs::path& project, const fs::path& temp) {
    const auto profiles = playtestProfiles(project, "eldoria");
    check(std::ranges::find(profiles, "melee") != profiles.end(), "Missing melee profile");
    const auto sourceRules = project / "gameplay/melee.json";
    const auto sourceLooks = project / "presentation/melee.json";
    const Json base{{"rules", readJson(sourceRules)}, {"appearance", readJson(sourceLooks)}};
    auto saved = base;
    saved["rules"]["npcs"][0]["health"] = 150;
    saved["appearance"]["npcs"][0]["native"] = 2266;
    auto working = saved;
    working["rules"]["npcs"][0]["health"] = 70;
    working["appearance"]["npcs"][0]["native"] = 2267;
    working["rules"]["items"].push_back({{"id",7}});
    working["rules"]["equipment"].push_back({{"item",7},{"required_attack",1},{"attack_ticks",5}});
    working["rules"]["npcs"][0]["loot"] = {{"item",7},{"quantity",1}};
    working["appearance"]["items"].push_back({{"id",7},{"native",8600},{"attack",401},{"ground_model",true}});
    Json live{{"open", true}, {"working", working}, {"committed", saved}};
    const auto run = [&](const char* path, bool committed) {
        return freezePlaytestProject(project, temp / path, "eldoria", "melee", live, committed);
    };
    const auto a = run("one", true);
    const auto b = run("two", false);
    check(a.npc(1) && a.npc(1)->nativeNpc == 2266 && readJson(a.gameplay) == saved.at("rules"),
          "Committed playtest mixed up rules and visuals");
    check(b.npc(1) && b.npc(1)->nativeNpc == 2267 && readJson(b.gameplay) == working.at("rules"),
          "Working profile was not used");
    check(a.weaponAttack(5) == 386 && !a.weaponAttack(7) && !a.item(7),
          "Pending weapon leaked into the committed playtest");
    check(b.weaponAttack(5) == 386 && b.weaponAttack(7) == 401 && b.item(7) &&
          b.item(7)->nativeItem == 8600 && b.item(7)->groundModel,
          "Working playtest lost weapon appearance or animation bindings");
    live["working"] = base;
    check(b.weaponAttack(7) == 401 && readJson(b.gameplay) == working.at("rules"),
          "Reverting temporary changes mutated the open tab");
    live["working"]["appearance"]["items"][4]["attack"] = 401;
    rejects([&]{ run("conflicting", false); });
    live["working"] = working;
    live["working"]["appearance"].erase("melee");
    rejects([&]{ run("no-melee", false); });
    check(a.animationBindings != b.animationBindings && a.animationProvenance != b.animationProvenance,
          "Tabs share content paths");
    rejects([&]{ run("one", false); });
    live["committed"].erase("appearance");
    rejects([&]{ run("invalid", true); });
    live = {{"open", false}};
    const auto fallback = run("source", true);
    check(readJson(fallback.gameplay) == base.at("rules"), "Unopened profile failed to load");
    fs::remove_all(temp / "two");
    check(readJson(a.gameplay) == saved.at("rules") && fs::exists(a.animationBindings),
          "Closing another tab mutated committed files");
    check(readJson(sourceRules) == base.at("rules") && readJson(sourceLooks) == base.at("appearance"),
          "Playtest modified source content");
    rejects([&]{ playtestProfiles(project, "../worlds/eldoria"); });
}
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    auto pattern = (fs::temp_directory_path() / "eldoria-playtest-content-XXXXXX").string();
    if (!::mkdtemp(pattern.data())) return 2;
    try { exercise(argv[1], pattern); }
    catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        fs::remove_all(pattern);
        return 1;
    }
    fs::remove_all(pattern);
    std::cout << "Playtest content isolation passed\n";
}
