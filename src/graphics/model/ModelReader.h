#pragma once

#include <filesystem>
#include <span>
#include <stdexcept>

#include "model/document/ModelDocument.h"

namespace eld::graphics {

enum class ModelFormat { Glb, Obj };
enum class ModelReadErrorKind { Io, Header, Chunk, Json, Structure, Bounds, ExternalUri, Unsupported };

class ModelReadError : public std::runtime_error {
public:
    ModelReadError(ModelReadErrorKind kind, const std::string& message)
        : std::runtime_error(message), kind_(kind) {}

    ModelReadErrorKind kind() const noexcept { return kind_; }

private:
    ModelReadErrorKind kind_;
};

class ModelReader {
public:
    ModelDocument read(std::span<const std::uint8_t> bytes, ModelFormat format) const;
    ModelDocument read(const std::filesystem::path& path) const;
};

}
