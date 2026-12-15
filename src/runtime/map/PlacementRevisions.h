#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include "PlacementEditor.h"

namespace eld::runtime::map {

class PlacementRevisions {
public:
    PlacementRevisions(std::filesystem::path workspace, std::filesystem::path baseCache,
                       const std::string& requestedRevision = {});

    const std::filesystem::path& cache() const { return cache_; }
    const std::string& revision() const { return revision_; }
    const PlacementIdentities& identities() const { return identities_; }
    std::uint64_t nextId() const { return nextId_; }
    const PlacementGroups& groups() const { return groups_; }
    std::uint64_t nextGroupId() const { return nextGroupId_; }

    // Publishes a new revision without changing the cache opened by this session.
    std::string save(const PlacementEditor& editor,
                     const eld::world::World& world, eld::world::TilePosition spawn);

    // Adopts a validated static registration against the current workspace head.
    std::string adoptRegistration(const std::filesystem::path& registration,
                                  std::optional<eld::world::TilePosition> baseSpawn);

private:
    std::string publish(const std::function<void(const std::filesystem::path&)>& prepare);
    std::filesystem::path root_;
    std::filesystem::path cache_;
    std::string fingerprint_;
    std::optional<std::string> bindingSeal_;
    std::string revision_;
    std::string expectedLatest_;
    PlacementIdentities identities_;
    PlacementGroups groups_;
    std::uint64_t nextGroupId_ = 1;
    std::uint64_t nextId_ = PlacementEditor::FirstNewId;
};

std::vector<std::uint8_t> encodeLocationSpawns(const eld::map::MapLocationData& spawns);

} // namespace eld::runtime::map
