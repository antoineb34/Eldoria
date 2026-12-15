#pragma once

#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>

#include "model/NativeModel.h"

namespace eld::model {

enum class ModelDecodeErrorKind { Header, Layout, Opcode, Reference };

class ModelDecodeError : public std::runtime_error {
public:
    ModelDecodeError(ModelDecodeErrorKind kind, const std::string& message)
        : std::runtime_error(message), kind_(kind) {}

    ModelDecodeErrorKind kind() const noexcept { return kind_; }

private:
    ModelDecodeErrorKind kind_;
};

class ModelDecoder {
public:
    NativeModel decode(
        std::span<const std::uint8_t> payload
    ) const;
};

}
