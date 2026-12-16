#pragma once

#include "explorer/tree/CacheTreeNode.h"

namespace eld::asset { class Assets; }

namespace eld::elforge {

class CacheTreeBuilder {
public:
    CacheTreeNode build(const eld::asset::Assets& assets) const;
};

}
