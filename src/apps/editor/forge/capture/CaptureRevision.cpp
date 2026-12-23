#include "capture/SceneCapture.h"
#include "../../../../diagnostics/Profile.h"
#include "cache/LayoutProbe.h"
#include "cache/NativeLayout.h"
#include "command/CommandSequence.h"
#include "command/CommandWriter.h"

#include <array>
#include <fstream>
#include <memory>
#include <stdexcept>

#include <openssl/evp.h>

namespace eld::forge {
namespace {

class Sha256 {
public:
    Sha256() {
        if (!digest_ || EVP_DigestInit_ex(digest_.get(), EVP_sha256(), nullptr) != 1) {
            throw std::runtime_error("Could not initialize a SHA-256 fingerprint");
        }
    }
    void add(std::string_view value) {
        if (EVP_DigestUpdate(digest_.get(),value.data(),value.size()) != 1) {
            throw std::runtime_error("Could not update a SHA-256 fingerprint");
        }
    }
    std::string result() {
        unsigned char bytes[32];
        unsigned length = 0;
        if (EVP_DigestFinal_ex(digest_.get(),bytes,&length) != 1 || length != sizeof(bytes)) {
            throw std::runtime_error("Could not finish a SHA-256 fingerprint");
        }
        std::string result;
        constexpr std::string_view Hex = "0123456789abcdef";
        for (auto byte : bytes) {
            result.push_back(Hex[byte >> 4]);
            result.push_back(Hex[byte & 15]);
        }
        return result;
    }
private:
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> digest_{EVP_MD_CTX_new(),EVP_MD_CTX_free};
};

void addFile(Sha256& digest, const std::filesystem::path& path, std::string_view cacheName = {}) {
    const auto length = std::filesystem::file_size(path);
    if (cacheName.empty()) {
        digest.add(std::to_string(length) + ":");
    } else {
        digest.add(std::string(cacheName) + ":" + std::to_string(length) + "\n");
    }
    std::ifstream file(path,std::ios::binary);
    if (!file) throw std::runtime_error("Cannot read revision input: "+path.string());
    std::array<char,64*1024> bytes{};
    std::uintmax_t count = 0;
    while (file.read(bytes.data(),bytes.size()) || file.gcount() > 0) {
        count += file.gcount();
        digest.add({bytes.data(),static_cast<std::size_t>(file.gcount())});
    }
    if (file.bad() || count != length) throw std::runtime_error("Revision input changed during fingerprinting");
}

}

std::string contentFingerprint(std::string_view bytes) {
    Sha256 digest;
    digest.add(bytes);
    return digest.result();
}

std::string cacheFingerprint(const std::filesystem::path& root) {
    const eld::diagnostics::Scope timing(eld::diagnostics::Stage::CacheFingerprint);
    cache::requireNativeLayout(root);
    Sha256 digest;
    for (const auto name : cache::NativeLayout::files) {
        addFile(digest,root/name,name);
    }
    return digest.result();
}

std::string recipeFingerprint(const CommandSequence& recipe) {
    Sha256 digest;
    digest.add(CommandWriter{}.write(recipe));
    // The writer already included every staged byte and decoder choice.
    // Supplement only path-based recipes with their external file contents.
    if (const auto* model = std::get_if<ModelTarget>(&recipe.target)) {
        if (const auto* imported = std::get_if<ImportedModel>(model); imported && !imported->file.empty())
            addFile(digest,imported->file);
    }
    if (const auto* image = std::get_if<ImageTarget>(&recipe.target)) {
        if (const auto* imported = std::get_if<ImportedImage>(image); imported && !imported->file.empty())
            addFile(digest,imported->file);
    }
    for (const auto& command : recipe.commands) {
        if (const auto* world = std::get_if<WorldCommand>(&command)) {
            if (const auto* imported = std::get_if<ImportRegion>(world); imported && !imported->staged) {
                addFile(digest,imported->terrain);
                addFile(digest,imported->locations);
            }
        }
    }
    return digest.result();
}

}
