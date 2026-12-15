#include "GltfReadError.h"

namespace eld::graphics {

GltfReadError::GltfReadError(GltfReadErrorKind kind, const std::string& message)
    : std::runtime_error(message), kind_(kind) {}

GltfReadErrorKind GltfReadError::kind() const noexcept {
    return kind_;
}

}
