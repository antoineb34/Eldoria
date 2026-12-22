#pragma once

#include "explorer/CacheSelection.h"
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <optional>
#include <utility>
#include <string_view>
#include <vector>

namespace eld::elforge {

enum class DocumentPresentation { Native, ModelDraft, WorldRegion, Playtest };

// The session owns the simulation and rendering resources. Its tab only carries
// the same kind of stable, opaque key as a hosted model or a native document.
inline constexpr std::string_view PlaytestPrefix="elforge/playtest/";

inline std::string playtestKey(std::uint64_t id) {
    return std::string(PlaytestPrefix) + std::to_string(id);
}

inline std::optional<std::uint64_t> playtestId(std::string_view key) noexcept {
    if (!key.starts_with(PlaytestPrefix)) return std::nullopt;
    key.remove_prefix(PlaytestPrefix.size());
    std::uint64_t id{};
    const auto end = key.data() + key.size();
    const auto result = std::from_chars(key.data(), end, id);
    if (result.ec != std::errc{} || result.ptr != end) return std::nullopt;
    return id;
}

inline constexpr std::string_view ModelDraftPrefix="forge/shared-model/";

inline bool isModelDraft(const CacheSelection& selection) noexcept {
    return selection.key.starts_with(ModelDraftPrefix);
}

enum class DocumentTabKind { Browse, Pinned, Follow };

struct ExplorerTab {
    CacheSelection selection;
    DocumentTabKind kind;
};

// Tabs own only presentation identities. Closing one cannot touch draft data.
// There is at most one slot each for browsing and for following an agent.
class DocumentTabs {
public:
    using Kind = DocumentTabKind;
    const ExplorerTab& operator[](std::size_t index) const { return tabs_[index]; }
    std::size_t size() const { return tabs_.size(); }

    bool contains(std::string_view key) const { return find(key) != tabs_.end(); }

    void open(const CacheSelection& selection, Kind kind) {
        if (selection.key.empty()) return;
        for (auto& tab : tabs_) {
            if (tab.selection.key != selection.key) continue;
            tab.selection = selection;
            if (kind == Kind::Pinned) tab.kind = kind;
            return;
        }
        if (kind != Kind::Pinned) {
            for (auto& tab : tabs_) {
                if (tab.kind != kind) continue;
                tab.selection = selection;
                return;
            }
        }
        tabs_.push_back({selection, kind});
    }

    void openPlaytest(CacheSelection& current, std::uint64_t id, std::string label) {
        // Keep the launch document available even after browsing another asset.
        detachFollow();
        open(current, Kind::Pinned);
        CacheSelection selection{.label=std::move(label), .key=playtestKey(id)};
        open(selection, Kind::Pinned);
        current = std::move(selection);
    }

    // Session disposal is deferred until the renderer no longer uses its frame.
    std::vector<std::uint64_t> takeClosedPlaytests() {
        return std::exchange(closedPlaytests_, {});
    }

    void follow(CacheSelection& current, CacheSelection next) {
        if (next.key.empty()) return;
        if (followKey_.empty() || current.key != followKey_)
            previousManualKey_ = current.key;
        if (contains(next.key)) {
            std::erase_if(tabs_, [&](const auto& tab) {
                return tab.kind == Kind::Follow && tab.selection.key != next.key;
            });
        }
        open(next, Kind::Follow);
        followKey_ = next.key;
        current = next;
    }

    // Manual navigation keeps the observed tab available for inspection.
    void detachFollow() { followKey_.clear(); }

    void leaveFollow(CacheSelection& current) {
        if (followKey_.empty()) return;
        const bool restore = current.key == followKey_;
        std::erase_if(tabs_, [](const auto& tab) { return tab.kind == Kind::Follow; });
        if (restore) {
            const auto manual = find(previousManualKey_);
            current = manual != tabs_.end() ? manual->selection : fallback(tabs_.size());
        }
        followKey_.clear();
        previousManualKey_.clear();
    }

    void close(std::size_t index, CacheSelection& current) {
        if (index >= tabs_.size()) return;
        if (const auto id = playtestId(tabs_[index].selection.key))
            closedPlaytests_.push_back(*id);
        const bool active = current.key == tabs_[index].selection.key;
        const bool observed = tabs_[index].kind == Kind::Follow;
        tabs_.erase(tabs_.begin() + index);
        if (!active) return;
        const auto previous = find(previousManualKey_);
        current = observed && previous != tabs_.end() ? previous->selection : fallback(index);
        detachFollow();
    }

private:
    std::vector<ExplorerTab> tabs_;
    std::vector<std::uint64_t> closedPlaytests_;
    std::string previousManualKey_, followKey_;

    std::vector<ExplorerTab>::const_iterator find(std::string_view key) const {
        return std::find_if(tabs_.begin(), tabs_.end(),
            [&](const auto& tab) { return tab.selection.key == key; });
    }
    CacheSelection fallback(std::size_t index) const {
        return tabs_.empty() ? CacheSelection{} :
            tabs_[std::min(index, tabs_.size() - 1)].selection;
    }
};

// Only playback controls cross a navigation boundary. The animation itself
// is resolved against the current document when the tab becomes active.
struct DocumentPlayback {
    double milliseconds;
    float speed;
    bool looping, playing;

    static DocumentPlayback capture(const auto& player) {
        return {player.sampleMilliseconds(), player.speed(), player.isLooping(), player.isPlaying()};
    }
    void restore(auto& player) const {
        player.setLooping(looping);
        player.seekMilliseconds(milliseconds);
        player.setSpeed(speed);
        player.setPlaying(playing);
    }
};

// The tab/document identity selects a presenter; no independent application
// mode can redirect an active document. Pending model creation has priority
// only until the Forge draft receives its document identity.
inline DocumentPresentation documentPresentation(const CacheSelection& selection,
                                                  bool modelRequestPending,
                                                  bool editRegion) noexcept {
    if (modelRequestPending || isModelDraft(selection))
        return DocumentPresentation::ModelDraft;
    if (playtestId(selection.key)) return DocumentPresentation::Playtest;
    if (editRegion && selection.type==CacheTreeNodeType::MapRegion)
        return DocumentPresentation::WorldRegion;
    return DocumentPresentation::Native;
}

} // namespace eld::elforge
