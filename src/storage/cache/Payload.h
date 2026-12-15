#pragma once

#include <cstddef>
#include <vector>

#include "Sector.h"

namespace eld::cache {

class Payload {
public:
    explicit Payload(std::vector<Sector> sectors);

    const std::vector<Sector>& sectors() const;
    std::size_t count() const;

private:
    std::vector<Sector> sectors_;
};

}
