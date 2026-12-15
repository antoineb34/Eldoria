#pragma once

#include <chrono>
#include <functional>
#include <optional>
#include <span>
#include <vector>

#include "ClassicLayout.h"
#include "GameplayPresentation.h"

namespace eld::client {

struct DamageNumber {
    InterfacePoint point;
    std::uint16_t damage;
};

class DamageHitsplats {
public:
    using Clock = std::chrono::steady_clock;
    using FindDrawableAnchor = std::function<std::optional<InterfacePoint>(DamageTarget)>;

    bool empty() const { return active_.empty(); }
    void add(std::span<const ConfirmedDamage> events, Clock::time_point now);
    std::vector<DamageNumber> present(Clock::time_point now, const CanvasTransform& transform,
                                     InterfaceRect viewport, const FindDrawableAnchor& findAnchor);

private:
    struct Active {
        ConfirmedDamage hit;
        Clock::time_point start;
    };

    std::uint64_t lastSerial_ = 0;
    std::vector<Active> active_;
};

} // namespace eld::client
