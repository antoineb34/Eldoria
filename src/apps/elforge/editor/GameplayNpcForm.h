#pragma once

#include <cstdint>
#include <nlohmann/json.hpp>

namespace eld::elforge {

// UI-only buffer, never a second gameplay document. Accepted changes still
// go through Forge. A remote revision cannot overwrite unapplied local fields.
struct GameplayNpcForm {
    using Json=nlohmann::json;
    Json baselineRule, baselineAppearance, rule, appearance;
    std::uint64_t revision=0;

    bool dirty() const { return rule!=baselineRule || appearance!=baselineAppearance; }
    bool stale(std::uint64_t current) const { return revision!=current; }
    void reset(const Json& r,const Json& a,std::uint64_t current) {
        *this={r,a,r,a,current};
    }
    void refresh(const Json& r,const Json& a,std::uint64_t current) {
        if (!dirty() && (rule.is_null() || stale(current))) reset(r,a,current);
    }
    Json command() const {
        return {{"type","npc.upsert"},{"rule",rule},{"appearance",appearance}};
    }
    void accepted() { baselineRule=rule; baselineAppearance=appearance; }
};
struct GameplayConfirmation {
    std::string scope, action;
    std::uint64_t revision=0;
    std::uint32_t binding=0;
    bool matches(const std::string& s,const char* a,std::uint64_t r,std::uint32_t b=0) const {
        return scope==s && action==a && revision==r && binding==b;
    }
};
}
