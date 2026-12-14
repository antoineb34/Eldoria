#include "ModelManager.h"

#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace eld::render {
namespace {

std::out_of_range invalidHandle(ModelHandle handle) {
    return std::out_of_range(
        "Invalid model handle " + std::to_string(handle.index) +
        " generation " + std::to_string(handle.generation));
}

}

ModelHandle ModelManager::create(ModelResource resource) {
    for (std::size_t meshIndex = 0; meshIndex < resource.meshes.size(); ++meshIndex) {
        const auto& mesh = resource.meshes[meshIndex];
        const auto fail = [meshIndex](const std::string& detail) {
            throw std::invalid_argument("Render model mesh " + std::to_string(meshIndex) + ": " + detail);
        };

        if (mesh.indices.size() % 3 != 0) {
            fail("index count must describe complete triangles");
        }
        for (const auto vertex : mesh.indices) {
            if (vertex >= mesh.vertices.size()) {
                fail("vertex index " + std::to_string(vertex) + " is outside the mesh");
            }
        }
        for (std::size_t sectionIndex = 0; sectionIndex < mesh.sections.size(); ++sectionIndex) {
            const auto& section = mesh.sections[sectionIndex];
            if (section.firstIndex > mesh.indices.size() ||
                section.indexCount > mesh.indices.size() - section.firstIndex ||
                section.firstIndex % 3 != 0 || section.indexCount % 3 != 0) {
                fail("section " + std::to_string(sectionIndex) + " has an invalid triangle range");
            }
            if (section.materialIndex >= resource.materials.size()) {
                fail("section " + std::to_string(sectionIndex) + " references missing material " +
                     std::to_string(section.materialIndex));
            }
        }
    }

    for (std::size_t index = 0; index < slots_.size(); ++index) {
        auto& slot = slots_[index];
        if (!slot.resource && slot.generation != 0) {
            slot.resource.emplace(std::move(resource));
            ++size_;
            return {static_cast<std::uint32_t>(index), slot.generation};
        }
    }

    if (slots_.size() > std::numeric_limits<std::uint32_t>::max()) {
        throw std::overflow_error("No model handle slots remain");
    }
    const auto index = static_cast<std::uint32_t>(slots_.size());
    slots_.push_back(Slot{std::move(resource)});
    ++size_;
    return {index, slots_.back().generation};
}

const ModelResource* ModelManager::find(ModelHandle handle) const noexcept {
    if (handle.index >= slots_.size()) {
        return nullptr;
    }

    const auto& slot = slots_[handle.index];
    if (slot.generation != handle.generation || !slot.resource) {
        return nullptr;
    }
    return &*slot.resource;
}

const ModelResource& ModelManager::get(ModelHandle handle) const {
    if (const auto* resource = find(handle)) {
        return *resource;
    }
    throw invalidHandle(handle);
}

bool ModelManager::isValid(ModelHandle handle) const noexcept {
    return find(handle) != nullptr;
}

void ModelManager::destroy(ModelHandle handle) {
    if (!isValid(handle)) {
        throw invalidHandle(handle);
    }

    auto& slot = slots_[handle.index];
    slot.resource.reset();
    // Generation zero marks an exhausted slot and prevents old handles reviving.
    ++slot.generation;
    --size_;
}

}
