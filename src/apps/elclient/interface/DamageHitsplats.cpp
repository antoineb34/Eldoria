#include "DamageHitsplats.h"

#include <algorithm>

namespace eld::client {
namespace {

constexpr auto Lifetime = std::chrono::milliseconds(850);
constexpr std::size_t MaxHitsplats = 32;

} // namespace

void DamageHitsplats::add(std::span<const ConfirmedDamage> events, Clock::time_point now) {
    for (const auto& event : events) {
        if (event.serial <= lastSerial_) {
            continue;
        }
        lastSerial_ = event.serial;
        if (event.appliedDamage == 0) {
            continue;
        }
        if (active_.size() == MaxHitsplats) {
            active_.erase(active_.begin());
        }
        active_.push_back({event, now});
    }
}

std::vector<DamageNumber> DamageHitsplats::present(Clock::time_point now, const CanvasTransform& transform,
                                                    InterfaceRect viewport,
                                                    const FindDrawableAnchor& findAnchor) {
    std::erase_if(active_, [now](const Active& active) { return now - active.start >= Lifetime; });
    std::vector<DamageNumber> numbers;
    if (!transform.valid()) {
        return numbers;
    }
    const auto drawable = transform.drawable(viewport);
    for (auto hit = active_.begin(); hit != active_.end(); ++hit) {
        const auto anchor = findAnchor(hit->hit.target);
        if (!anchor || !drawable.contains(*anchor)) {
            continue;
        }
        const auto newer = std::count_if(hit + 1, active_.end(), [hit](const Active& other) {
            return other.hit.target == hit->hit.target;
        });
        auto point = transform.drawableToCanvas(*anchor);
        const float age = std::chrono::duration<float>(now - hit->start) / Lifetime;
        point.y -= 8.0f * age + 14.0f * newer;
        numbers.push_back({point, hit->hit.appliedDamage});
    }
    return numbers;
}

} // namespace eld::client
