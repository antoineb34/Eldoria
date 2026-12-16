#pragma once

#include <stdexcept>
#include <string>

namespace eld::graphics {

enum class ModelCompileErrorKind { Scene, Primitive, Accessor, Coordinate, Index, Material, Texture, Skin, NativeLimit };

class ModelCompileError : public std::runtime_error {
public:
    ModelCompileError(ModelCompileErrorKind kind, const std::string& message);
    ModelCompileErrorKind kind() const noexcept;

private:
    ModelCompileErrorKind kind_;
};

}
