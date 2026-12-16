#pragma once

#include "definition/widget/WidgetDefinition.h"

namespace eld::interface {

class WidgetEncoder {
public:
    // Encode the fields after the record's ID and optional parent marker.
    std::vector<std::uint8_t> encode(const WidgetDefinition& definition) const;
};

}
