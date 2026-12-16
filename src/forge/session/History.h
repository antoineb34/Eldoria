#pragma once

#include <utility>
#include <vector>

namespace eld::forge {

template<class Draft>
class History {
public:
    void record(const Draft& before) {
        previous_.push_back(before);
        following_.clear();
    }

    bool undo(Draft& value) { return exchange(value, previous_, following_); }
    bool redo(Draft& value) { return exchange(value, following_, previous_); }

    void clear() { previous_.clear(); following_.clear(); }

private:
    static bool exchange(Draft& value, std::vector<Draft>& from, std::vector<Draft>& to) {
        if (from.empty()) return false;
        to.push_back(value);
        value = std::move(from.back());
        from.pop_back();
        return true;
    }

    std::vector<Draft> previous_;
    std::vector<Draft> following_;
};

}
