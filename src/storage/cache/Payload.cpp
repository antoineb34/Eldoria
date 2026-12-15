#include "Payload.h"

#include <utility>

namespace eld::cache {

Payload::Payload(std::vector<Sector> sectors)
    : sectors_(std::move(sectors)) {
}

const std::vector<Sector>& Payload::sectors() const {
    return sectors_;
}

std::size_t Payload::count() const {
    return sectors_.size();
}

}
