#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <string_view>
#include <utility>

namespace eld::diagnostics {

enum class Stage {
    SocketRead, SocketWrite, RecipeRead, RecipeParse, RecipeValidation, References, CommandExecution,
    CacheRead, CacheDecode, CacheWrite, CacheCopy, CacheFingerprint, AssetLoad, ModelCompile, RegionBuild, Terrain, Procedural,
    ScenePreparation, Rendering, ImageEncoding, Validation, Publication, DependencyReload, Recovery,
    JournalWrite, Count
};

inline constexpr std::array StageNames{
    "socket_read", "socket_write", "recipe_read", "recipe_parse", "recipe_validation", "reference_resolution",
    "command_execution", "cache_read", "cache_decode", "cache_write", "cache_copy", "cache_fingerprint",
    "asset_load", "model_compile",
    "region_build", "terrain", "procedural", "scene_preparation", "rendering", "image_encoding", "validation", "publication",
    "dependency_reload", "session_recovery", "journal_write"
};
static_assert(StageNames.size() == static_cast<std::size_t>(Stage::Count));

struct Measurement {
    std::uint64_t count = 0;
    std::uint64_t totalUs = 0;
    std::uint64_t maxUs = 0;
    std::uint64_t bytes = 0;
};

struct Profile {
    std::array<Measurement, StageNames.size()> stages{};
    std::uint64_t renderCacheHits = 0;
    std::uint64_t renderCacheMisses = 0;
};

inline thread_local Profile* currentProfile = nullptr;

class ProfileBinding {
public:
    explicit ProfileBinding(Profile* profile) noexcept : previous_(std::exchange(currentProfile, profile)) {}
    ~ProfileBinding() { currentProfile = previous_; }
    ProfileBinding(const ProfileBinding&) = delete;
    ProfileBinding& operator=(const ProfileBinding&) = delete;

private:
    Profile* previous_;
};

class Scope {
public:
    explicit Scope(Stage stage, std::uint64_t bytes = 0) noexcept
        : measurement_(currentProfile ? &currentProfile->stages[static_cast<std::size_t>(stage)] : nullptr),
          bytes_(bytes) {
        if (measurement_) start_ = Clock::now();
    }
    ~Scope() {
        if (!measurement_) return;
        const auto us = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start_).count());
        ++measurement_->count;
        measurement_->totalUs += us;
        measurement_->maxUs = std::max(measurement_->maxUs, us);
        measurement_->bytes += bytes_;
    }
    void bytes(std::uint64_t bytes) noexcept { bytes_ = bytes; }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    using Clock = std::chrono::steady_clock;
    Measurement* measurement_;
    std::uint64_t bytes_;
    Clock::time_point start_{};
};

template<class Function>
decltype(auto) measure(Stage stage, Function&& function) {
    const Scope scope(stage);
    return std::forward<Function>(function)();
}

inline void renderCacheLookup(bool hit) noexcept {
    if (currentProfile) {
        if (hit) ++currentProfile->renderCacheHits;
        else ++currentProfile->renderCacheMisses;
    }
}

}
