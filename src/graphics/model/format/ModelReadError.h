#pragma once

#include <stdexcept>
#include <string>

namespace eld::graphics {

enum class ModelReadErrorKind { Io, Header, Chunk, Json, Structure, Bounds, ExternalUri, Unsupported };

class ModelReadError : public std::runtime_error {
public:
    ModelReadError(ModelReadErrorKind kind, const std::string& message)
        : std::runtime_error(message), kind_(kind) {}

    ModelReadErrorKind kind() const noexcept { return kind_; }

private:
    ModelReadErrorKind kind_;
};

}
