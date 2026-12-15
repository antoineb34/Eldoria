#pragma once

#include <memory>

struct cgltf_data;

namespace eld::graphics {

class GltfReader;

class GltfDocument {
public:
    // The native glTF object graph and its embedded buffer share this lifetime.
    const cgltf_data& structures() const { return *data_; }

private:
    friend class GltfReader;

    explicit GltfDocument(std::shared_ptr<const cgltf_data> data);
    std::shared_ptr<const cgltf_data> data_;
};

}
