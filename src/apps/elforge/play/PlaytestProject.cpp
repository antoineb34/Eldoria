#include "play/PlaytestProject.h"

#include <fstream>
#include <stdexcept>

#include "apps/content/ContentJson.h"

namespace eld::elforge {
namespace {
namespace fs = std::filesystem;
using app::content::Json;

fs::path sourcePath(const fs::path& root, const fs::path& relative) {
    if (relative.empty() || relative.is_absolute())
        throw std::invalid_argument("Expected a project-relative playtest input");
    const auto absolute = fs::canonical(root / relative);
    const auto child = absolute.lexically_relative(root);
    if (child.empty() || *child.begin() == ".." || !fs::is_regular_file(absolute))
        throw std::invalid_argument("Invalid playtest input " + relative.string());
    return absolute;
}

Json worldDocument(const fs::path& root, const std::string& world) {
    if (world.empty() || world.find_first_not_of(
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != std::string::npos)
        throw std::invalid_argument("Invalid playtest world name");
    auto doc = app::content::readJson(sourcePath(root, "worlds/" + world + ".json"));
    app::content::version(doc);
    if (!doc.at("profiles").is_object()) throw std::invalid_argument("Invalid playtest profiles");
    return doc;
}

void writeJson(const fs::path& path, const Json& data) {
    std::ofstream out;
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out.open(path, std::ios::binary);
    out << data;
    out.close();
}
}

std::vector<std::string> playtestProfiles(const fs::path& project, const std::string& world) {
    const auto doc = worldDocument(fs::canonical(project), world);
    std::vector<std::string> profiles;
    for (const auto& [key, value] : doc.at("profiles").items()) profiles.push_back(key);
    return profiles;
}

app::content::ProjectContent freezePlaytestProject(
    const fs::path& project, const fs::path& destination,
    const std::string& world, const std::string& profile,
    const Json& gameplay, bool committed) {
    const auto root = fs::canonical(project);
    auto doc = worldDocument(root, world);
    auto& entry = doc.at("profiles").at(profile);
    if (!fs::create_directory(destination))
        throw std::runtime_error("Playtest content directory already exists");
    fs::create_directory(destination / "worlds");

    // Copy only inputs consumed by this run. Never use a source-controlled
    // relative path as an output path or rewrite the original manifests.
    const auto input = [&](const Json& path) {
        return sourcePath(root, path.get<std::string>());
    };
    for (const auto key : {"animation_bindings", "animation_provenance"}) {
        const auto name = std::string(key) + ".csv";
        fs::copy_file(input(doc.at(key)), destination / name);
        doc[key] = name;
    }
    if (gameplay.value("open", false)) {
        const auto& pair = gameplay.at(committed ? "committed" : "working");
        writeJson(destination / "rules.json", pair.at("rules"));
        writeJson(destination / "appearance.json", pair.at("appearance"));
    } else {
        fs::copy_file(input(entry.at("gameplay")), destination / "rules.json");
        fs::copy_file(input(entry.at("appearance")), destination / "appearance.json");
    }
    entry["gameplay"] = "rules.json";
    entry["appearance"] = "appearance.json";
    writeJson(destination / "worlds" / (world + ".json"), doc);
    // Reuse the same loader as ElServer and ElClient for both sides.
    return app::content::load(destination, world, profile);
}
}
