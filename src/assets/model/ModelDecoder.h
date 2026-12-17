#pragma once
#include "binary/BinaryLayout.h"

#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>

#include "assets/model/Model.h"

namespace eld::assets::model {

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
    Model decode(
        std::span<const std::uint8_t> payload, eld::binary::BinaryLayout* layout = nullptr
    ) const;
};

}
