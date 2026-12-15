#pragma once

#include <stdexcept>
#include <string>

namespace eld::graphics {

enum class GltfReadErrorKind { Io, Header, Chunk, Json, Structure, Bounds, ExternalUri };

class GltfReadError : public std::runtime_error {
public:
    GltfReadError(GltfReadErrorKind kind, const std::string& message);
    GltfReadErrorKind kind() const noexcept;

private:
    GltfReadErrorKind kind_;
};

}
