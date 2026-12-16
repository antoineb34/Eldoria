// Read-only stock asset checks for the woodcutting milestone handoff.
#include "animation/AnimationFrameTable.h"
#include "animation/AnimationStore.h"
#include "cache/Cache.h"
#include "definition/identity_kit/IdentityKitStore.h"
#include "definition/item/ItemStore.h"
#include "definition/location/LocationStore.h"
#include "model/ModelStore.h"
#include "region/RegionStore.h"
#include "graphics/animation/ModelAnimator.h"
#include "definition/sequence/SequenceStore.h"
#include "animation/SequenceAssembler.h"
#include "views/item/ItemAnimationPresets.h"
#include "views/item/ItemView.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <tuple>

namespace {
std::uint16_t id(std::string_view input) {
    std::uint16_t value{};
    const auto [end, error] = std::from_chars(input.begin(), input.end(), value);
    if (error != std::errc{} || end != input.end()) {
        throw std::invalid_argument("Expected a 16-bit unsigned ID");
    }
    return value;
}

std::string lowercase(std::string text) {
    std::ranges::transform(text, text.begin(), [](unsigned char c) { return std::tolower(c); });
    return text;
}

bool hasChopAction(const eld::location::LocationDefinition& definition) {
    return std::ranges::any_of(definition.actions, [](const auto& action) {
        return lowercase(action).starts_with("chop");
    });
}

void listScenery(const eld::cache::Cache& cache, const eld::assets::model::ModelStore& models, std::uint16_t region) {
    const eld::region::RegionStore maps(cache);
    const eld::location::LocationStore locations(cache);
    std::set<std::uint16_t> presented;
    for (const auto& spawn : maps.read(region).locations) {
        const auto definitionOwner = locations.read(spawn.definitionId);
        const auto& definition = *definitionOwner;
        if (!hasChopAction(definition) && lowercase(definition.name).find("stump") == std::string::npos) {
            continue;
        }
        presented.insert(spawn.definitionId);
        std::cout << "spawn\t" << spawn.definitionId << '\t' << definition.name << '\t' << +spawn.level << '\t'
                  << spawn.position.x << '\t' << spawn.position.y << '\t' << +spawn.shape << '\t' << +spawn.rotation
                  << '\n';
    }
    for (const auto locId : locations.listIds()) {
        const auto definitionOwner = locations.read(locId);
        const auto& definition = *definitionOwner;
        if (lowercase(definition.name).find("stump") == std::string::npos && !presented.contains(locId)) {
            continue;
        }
        for (const auto& reference : definition.models) {
            const auto loaded = models.read(reference.id);
            const auto& mesh = *loaded;
            const auto [bottom, top] = std::ranges::minmax_element(mesh.vertices, {}, &eld::assets::model::Vertex::y);
            std::cout << "scenery\t" << locId << '\t' << definition.name << '\t' << reference.id << '\t'
                      << (reference.type ? static_cast<int>(*reference.type) : -1) << '\t' << +definition.width
                      << '\t' << +definition.length << '\t' << definition.solid << '\t' << mesh.faces.size()
                      << '\t' << (top != mesh.vertices.end() ? (top->y - bottom->y) * definition.scaleY / 16384.f : 0.f)
                      << '\n';
        }
    }
}

void checkAxe(const eld::cache::Cache& cache, const eld::assets::model::ModelStore& models,
              std::uint16_t itemId) {
    const eld::item::ItemStore items(cache);
    const eld::identity_kit::IdentityKitStore kits(cache);
    const eld::animation::AnimationStore animations(cache);
    const eld::animation::AnimationFrameTable table(animations);
    const eld::sequence::SequenceStore definitions(cache);
    const eld::graphics::SequenceAssembler sequences(definitions, table);
    const auto itemOwner = items.read(itemId);
    const auto& item = *itemOwner;
    if (!item.inventoryModelId || models.read(*item.inventoryModelId)->faces.empty()) {
        throw std::runtime_error("Missing native inventory model for " + item.name);
    }
    const auto axeBindings = eld::elforge::ItemAnimationPresets::actions(item);
    const auto woodcut = std::ranges::find_if(axeBindings, [](const auto& candidate) {
        return candidate.variant == "Woodcut";
    });
    if (woodcut == axeBindings.end() || !woodcut->sequenceId) {
        throw std::runtime_error("Existing presentation presets have no Woodcut binding for " + item.name);
    }
    const auto& sequence = sequences.read(*woodcut->sequenceId);
    if (sequence.resolvedFrames.empty() || sequence.resolvedFrames.size() != sequence.data.frames.size()) {
        throw std::runtime_error("Missing native frames for " + item.name);
    }
    for (const auto gender : {eld::elforge::ItemViewGender::Male, eld::elforge::ItemViewGender::Female}) {
        const bool male = gender == eld::elforge::ItemViewGender::Male;
        const auto equipped = eld::elforge::ItemView{}.buildEquipped(item, gender, kits, models);
        if (!equipped) {
            throw std::runtime_error("Could not build an equipped native axe model for " + item.name);
        }
        std::size_t axeVertices = 0;
        std::ostringstream modelIds;
        const auto& wornIds = male ? item.maleModelIds : item.femaleModelIds;
        for (const auto modelId : wornIds) {
            if (modelId) {
                if (axeVertices) modelIds << ',';
                modelIds << *modelId;
                axeVertices += models.read(*modelId)->vertices.size();
            }
        }
        if (axeVertices == 0 || axeVertices >= equipped->vertices.size()) {
            throw std::runtime_error("Missing axe or avatar geometry for " + item.name);
        }
        std::set<std::vector<std::tuple<float, float, float>>> poses;
        std::set<std::vector<std::tuple<float, float, float>>> axePoses;
        std::size_t translated = 0;
        std::size_t rotated = 0;
        for (const auto& frame : sequence.resolvedFrames) {
            const auto result = eld::graphics::ModelAnimator{}.apply(
                *equipped, *frame.primary.frame, frame.primary.skeleton);
            if (result.stats.invalidSkeletonSlots) {
                throw std::runtime_error("Invalid skeleton slots for " + item.name);
            }
            translated += result.stats.translatedVertices;
            rotated += result.stats.rotatedVertices;
            std::vector<std::tuple<float, float, float>> pose;
            for (const auto& vertex : result.mesh.vertices) {
                pose.emplace_back(vertex.x, vertex.y, vertex.z);
            }
            axePoses.emplace(pose.end() - axeVertices, pose.end());
            poses.insert(std::move(pose));
        }
        if (poses.size() < 2 || axePoses.size() < 2) {
            throw std::runtime_error("Native animation did not move the axe for " + item.name);
        }
        std::cout << "axe\t" << itemId << '\t' << item.name << '\t' << *woodcut->sequenceId << '\t'
                  << (male ? "male" : "female") << '\t' << *item.inventoryModelId << '\t'
                  << modelIds.str() << '\t' << sequence.resolvedFrames.size() << '\t'
                  << poses.size() << '\t' << axePoses.size() << '\t' << translated << '\t' << rotated << '\n';
    }
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 4) {
            throw std::invalid_argument("Usage: woodcutting-probe CACHE REGION AXE_ID [AXE_ID ...]");
        }
        const eld::cache::Cache cache(argv[1]);
        const eld::assets::model::ModelStore models(cache);
        listScenery(cache, models, id(argv[2]));
        for (int index = 3; index < argc; ++index) {
            checkAxe(cache, models, id(argv[index]));
        }
    } catch (const std::exception& error) {
        std::cerr << "woodcutting probe: " << error.what() << '\n';
        return 1;
    }
}
