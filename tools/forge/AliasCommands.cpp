#include "AliasCommands.h"

#include <iostream>
#include <nlohmann/json.hpp>

#include "QueryArguments.h"
#include "inspection/AssetAliases.h"
#include "session/Validation.h"

namespace {
using namespace eld::forge;
using nlohmann::json;

[[noreturn]] void usage() {
    throw ForgeError(ErrorKind::Recipe,
        "Usage: forge CACHE aliases get KEY | set KEY NAME [EXPECTED] | clear KEY [EXPECTED] | list [QUERY [OFFSET [LIMIT]]]");
}

json list(const AssetAliases& catalog, std::span<char*> args) {
    if (args.size() > 4) usage();
    const auto query = AssetAliases::normalize(args.size() > 1 ? args[1] : "");
    const auto offset = args.size() > 2 ? queryNumber<std::size_t>(args[2]) : 0;
    const auto limit = args.size() > 3 ? queryNumber<std::size_t>(args[3],1,250) : 50;
    std::size_t matched = 0;
    json entries = json::array(), next;
    for (const auto& [key,name] : catalog.entries()) {
        if (!query.empty() && AssetAliases::normalize(key).find(query) == std::string::npos &&
            AssetAliases::normalize(name).find(query) == std::string::npos) continue;
        if (matched++ < offset) continue;
        if (entries.size() == limit) {
            next = offset + limit;
            break;
        }
        entries.push_back({{"key",key},{"alias",name}});
    }
    return {{"ok",true},{"aliases",std::move(entries)},{"next_offset",next}};
}

} // namespace

int runAliasCommands(const std::filesystem::path& cache, std::span<char*> args) {
    if (args.empty()) usage();
    if (!std::filesystem::is_directory(cache))
        throw ForgeError(ErrorKind::Target,"Choose the source cache directory used by ElForge");
    AssetAliases catalog;
    catalog.open(AssetAliases::pathFor(cache));
    const std::string_view verb = args.front();
    if (verb == "list") {
        std::cout << list(catalog,args).dump() << '\n';
        return 0;
    }
    if (args.size() < 2 || !*args[1]) usage();
    const std::string key = args[1];
    json result{{"ok",true},{"key",key}};
    if (verb == "set" || verb == "clear") {
        const std::size_t count = verb == "set" ? 3 : 2;
        if (args.size() < count || args.size() > count + 1 || (verb == "set" && !*args[2])) usage();
        std::optional<std::string_view> expected;
        if (args.size() > count) expected = args[count];
        result["changed"] = catalog.rename(key,verb == "set" ? args[2] : "",expected);
    } else if (verb != "get" || args.size() != 2) usage();
    result["alias"] = catalog.alias(key);
    std::cout << result.dump() << '\n';
    return 0;
}
