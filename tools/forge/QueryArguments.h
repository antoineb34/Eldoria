#pragma once

#include <charconv>
#include <cmath>
#include <limits>

#include "session/Validation.h"

template<class T>
T queryNumber(std::string_view text, T minimum = 0, T maximum = std::numeric_limits<T>::max()) {
    T value{};
    const auto [last, err] = std::from_chars(text.data(),text.data()+text.size(),value);
    if (err != std::errc{} || last != text.data()+text.size() || !(value >= minimum && value <= maximum)) {
        throw eld::forge::ForgeError(eld::forge::ErrorKind::Recipe,"Numeric argument outside its supported range");
    }
    return value;
}
