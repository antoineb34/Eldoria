#pragma once

#include <utility>
#include <cstddef>
#include <deque>

namespace eld::forge {

template<class Draft>
class History {
public:
    // The session saves complete drafts so each successful recipe is one undo step.
    // Retain the most recent states without allowing a long session to grow without bound.
    static constexpr std::size_t MaximumSnapshots = 64;

    void record(const Draft& before) {
        previous_.push_back(before);
        if (previous_.size() > MaximumSnapshots) previous_.pop_front();
        following_.clear();
    }

    bool undo(Draft& value) { return exchange(value, previous_, following_); }
    bool redo(Draft& value) { return exchange(value, following_, previous_); }

    void clear() { previous_.clear(); following_.clear(); }

private:
    static bool exchange(Draft& value, std::deque<Draft>& from, std::deque<Draft>& to) {
        if (from.empty()) return false;
        to.push_back(value);
        value = std::move(from.back());
        from.pop_back();
        return true;
    }

    std::deque<Draft> previous_;
    std::deque<Draft> following_;
};

}
