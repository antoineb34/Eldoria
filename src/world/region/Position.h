#pragma once

namespace eld::world {

// Integer coordinates within a single region plane, increasing east and north.
struct Position {
    int x = 0;
    int y = 0;

    bool operator==(const Position&) const = default;
};

}
