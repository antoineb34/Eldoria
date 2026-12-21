#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <istream>
#include <ostream>
#include <string>

namespace eld::elforge {

// Presentation only. This file never stores authoring data or revisions.
struct ExplorerPreferences {
    float navigation = 240.f, inspector = 420.f, relationships = 126.f;
    bool showNavigation = true, showInspector = true, showRelationships = true;
    bool grid = true, orbit = false;
    std::uint32_t sections = 1;
    bool solid = true, wire = false, vertices = false, normals = false, bounds = false, axes = false;

    bool read(std::istream& input) {
        ExplorerPreferences next;
        std::string version;
        if (!(input >> version) || version != "explorer-v1" ||
            !(input >> next.navigation >> next.inspector >> next.relationships
              >> next.showNavigation >> next.showInspector >> next.showRelationships
              >> next.grid >> next.orbit >> next.sections
              >> next.solid >> next.wire >> next.vertices >> next.normals >> next.bounds >> next.axes))
            return false;
        if (!std::isfinite(next.navigation) || !std::isfinite(next.inspector) ||
            !std::isfinite(next.relationships)) return false;
        next.navigation = std::clamp(next.navigation,100.f,1600.f);
        next.inspector = std::clamp(next.inspector,100.f,1600.f);
        next.relationships = std::clamp(next.relationships,100.f,1000.f);
        next.sections &= 1023u;
        *this = next;
        return true;
    }

    void write(std::ostream& output) const {
        output << "explorer-v1 " << navigation << ' ' << inspector << ' ' << relationships
               << ' ' << showNavigation << ' ' << showInspector << ' ' << showRelationships
               << ' ' << grid << ' ' << orbit << ' ' << sections
               << ' ' << solid << ' ' << wire << ' ' << vertices << ' ' << normals
               << ' ' << bounds << ' ' << axes << '\n';
    }
};

}
