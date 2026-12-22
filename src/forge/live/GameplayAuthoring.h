#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace eld::cache { class Cache; }

namespace eld::forge::live {

// One profile document owns the gameplay and appearance manifests together.
// Native assets remain in the existing cache project. This state is replayed
// by Workspace's authenticated, revision-checked journal.
class GameplayAuthoring {
public:
    using Json = nlohmann::json;
    Json inspect(const Json& request) const;
    Json status() const;
    Json profiles(const std::filesystem::path& project, const Json& request) const;
    Json change(const std::string& agent, const std::string& editor,
                const std::filesystem::path& project, const cache::Cache& committedCache,
                const Json& request, const Json* replay = nullptr);
private:
    struct Document {
        std::string owner;
        std::uint64_t revision = 0, commitRevision = 0;
        Json committed;
        std::vector<Json> history;
        std::size_t cursor = 0;
    };
    std::map<std::string, Document> documents_;
    static Json summary(const Document& doc);
};

}
