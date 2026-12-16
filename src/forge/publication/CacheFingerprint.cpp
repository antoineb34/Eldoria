#include "publication/CacheFingerprint.h"

#include <array>
#include <fstream>
#include <iomanip>
#include <memory>
#include <sstream>
#include <stdexcept>

#include <openssl/evp.h>

namespace eld::forge {
namespace {
namespace fs = std::filesystem;
constexpr std::array CacheFiles{
    "main_file_cache.dat", "main_file_cache.idx0", "main_file_cache.idx1",
    "main_file_cache.idx2", "main_file_cache.idx3", "main_file_cache.idx4"
};

}

std::string cacheFingerprint(const std::filesystem::path& root)
{
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> digest(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!digest || EVP_DigestInit_ex(digest.get(), EVP_sha256(), nullptr) != 1) {
        throw std::runtime_error("Cannot initialize cache fingerprint");
    }

    std::array<char, 65536> buffer;
    for (const auto* name : CacheFiles) {
        const auto file = root / name;
        std::ifstream input(file, std::ios::binary);
        if (!input) {
            throw std::runtime_error("Cannot open " + file.string());
        }
        const auto header = std::string(name) + ":" + std::to_string(fs::file_size(file)) + "\n";
        if (EVP_DigestUpdate(digest.get(), header.data(), header.size()) != 1) {
            throw std::runtime_error("Cannot update cache fingerprint");
        }
        while (input.read(buffer.data(), buffer.size()) || input.gcount() != 0) {
            if (EVP_DigestUpdate(digest.get(), buffer.data(), input.gcount()) != 1) {
                throw std::runtime_error("Cannot update cache fingerprint");
            }
        }
        if (!input.eof() || input.bad()) {
            throw std::runtime_error("Cannot read " + file.string());
        }
    }
    std::array<unsigned char, EVP_MAX_MD_SIZE> bytes;
    unsigned size = 0;
    if (EVP_DigestFinal_ex(digest.get(), bytes.data(), &size) != 1) {
        throw std::runtime_error("Cannot finish cache fingerprint");
    }
    std::ostringstream result;
    result << std::hex << std::setfill('0');
    for (unsigned i = 0; i < size; ++i) {
        result << std::setw(2) << static_cast<unsigned>(bytes[i]);
    }
    return result.str();
}

}
