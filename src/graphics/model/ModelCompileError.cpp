#include "ModelCompileError.h"

namespace eld::graphics {

ModelCompileError::ModelCompileError(ModelCompileErrorKind kind, const std::string& message)
    : std::runtime_error(message), kind_(kind) {}

ModelCompileErrorKind ModelCompileError::kind() const noexcept {
    return kind_;
}

}
