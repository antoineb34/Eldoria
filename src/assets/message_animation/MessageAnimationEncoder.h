#pragma once

#include <cstdint>
#include <vector>

#include "message_animation/MessageAnimationData.h"

namespace eld::message_animation {

class MessageAnimationEncoder {
public:
    std::vector<std::uint8_t> encode(const MessageAnimationData& data) const;
};

}
