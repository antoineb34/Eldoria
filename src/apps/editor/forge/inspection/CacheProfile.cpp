#include "inspection/CacheProfile.h"

#include <stdexcept>
#include <optional>
#include <string>
#include <utility>

#include <nlohmann/json.hpp>

#include "cache/Cache.h"
#include "cache/IntegrityCheck.h"
#include "cache/LayoutProbe.h"
#include "inspection/AssetCapabilities.h"
#include "inspection/AssetInspection.h"
#include "publication/CacheFingerprint.h"

namespace eld::forge {
namespace {

using Json = nlohmann::json;

template<class T>
Json optionalNumber(const std::optional<T>& value) {
    return value ? Json(static_cast<std::uintmax_t>(*value)) : Json(nullptr);
}

Json counts(const cache::IntegrityCounts& input) {
    return {{"slots",input.slots},{"empty_slots",input.emptySlots},{"files",input.files},
            {"stored_bytes",input.storedBytes},{"sectors",input.sectors},{"issue_count",input.issueCount}};
}

Json integrityResult(const cache::IntegrityReport& input) {
    Json indexes = Json::array(), issues = Json::array();
    for (const auto& index : input.indexes)
        indexes.push_back({{"index",static_cast<unsigned>(index.index)},{"counts",counts(index.counts)}});
    for (const auto& issue : input.issues)
        issues.push_back({{"code",issue.code},{"message",issue.message},{"index",optionalNumber(issue.index)},
                          {"file",optionalNumber(issue.file)},{"sector",optionalNumber(issue.sector)}});
    return {{"valid",input.valid()},{"totals",counts(input.totals)},
            {"indexes",std::move(indexes)},{"issues",std::move(issues)}};
}

}

Json nativeAssetCapabilities() {
    Json capabilities = Json::object();
    for (const auto& entry : NativeCapabilities) {
        capabilities[entry.family] = {
            {"preview",entry.preview},{"edit",entry.edit},{"create",entry.create},{"copy",entry.copy},
            {"import",entry.importFile},{"export",entry.exportFormat},{"project_commit",entry.edit},
            {"limitation",entry.limitation},{"inspect_as",Json::array()}
        };
    }
    for (const auto family : AssetInspection::families())
        capabilities.at(assetActionFamily(family)).at("inspect_as").push_back(family);
    return capabilities;
}

Json inspectCacheProfile(const std::filesystem::path& root, bool verify) {
    const auto layout = cache::probeLayout(root);
    Json result = {
        {"format","eldoria.forge.cache_profile"},{"version",1},{"ok",!verify},
        {"layout",layout.layout},{"status",layout.status},{"summary",layout.summary},
        {"profile",nullptr},{"game",nullptr},{"revision",nullptr},{"source_snapshot",nullptr},
        {"capabilities",Json::object()},{"files",Json::array()},{"issues",Json::array()},
        {"integrity",nullptr},{"verification_requested",verify}
    };
    for (const auto& file : layout.files)
        result["files"].push_back({{"name",file.name},{"bytes",optionalNumber(file.bytes)},
                                   {"index",optionalNumber(file.index)},{"slots",optionalNumber(file.slots)}});
    for (const auto& issue : layout.issues)
        result["issues"].push_back({{"code",issue.code},{"message",issue.message}});
    if (!layout.compatible()) return result;

    // A structural check is separate from normal startup. It cannot select a
    // different game's codecs, approve a build, or grant publication rights.
    if (verify) {
        const auto fail = [&](std::string_view status, std::string_view summary) {
            result["status"] = status;
            result["summary"] = summary;
            result["issues"].push_back({{"code",status},{"message",summary}});
        };
        try {
            const auto before = cacheFingerprint(root);
            const auto integrity = cache::checkIntegrity(cache::Cache(root));
            if (before != cacheFingerprint(root)) {
                fail("changed","Cache contents changed during verification. Retry with a stable copy.");
                return result;
            }
            result["source_snapshot"] = before;
            result["integrity"] = integrityResult(integrity);
            if (!integrity.valid()) {
                fail("corrupt","Storage verification failed. Inspect the index, file and sector diagnostics.");
                return result;
            }
            result["summary"] = "Referenced DAT chains passed verification. Game revision and record codecs remain unverified.";
            result["ok"] = true;
        } catch (const std::runtime_error&) {
            fail("inaccessible","Could not read a stable cache snapshot. Check access and refresh the directory.");
            return result;
        }
    }
    result["profile"] = NativeProfile;
    result["capabilities"] = nativeAssetCapabilities();
    return result;
}

}
