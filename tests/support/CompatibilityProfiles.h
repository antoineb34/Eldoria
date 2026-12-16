#pragma once

#include "apps/content/ProjectContent.h"

namespace eld::test {

inline const auto& oakwatchProfile() {
    static const auto project = app::content::load(app::content::defaultDirectory(), "eldoria", "oakwatch");
    return project;
}

inline const auto& meleeProfile() {
    static const auto project = app::content::load(app::content::defaultDirectory(), "eldoria", "melee");
    return project;
}

inline const auto& skillingProfile() {
    static const auto project = app::content::load(app::content::defaultDirectory(), "eldoria", "skilling-draft");
    return project;
}

}
