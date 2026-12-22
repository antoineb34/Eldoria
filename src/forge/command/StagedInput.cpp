#include "command/StagedInput.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cctype>
#include <span>
#include <string_view>
#include <utility>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <openssl/evp.h>

#include "capture/SceneCapture.h"
#include "command/RecipeJson.h"

namespace eld::forge {
namespace {

using recipe::bad;
using recipe::Json;

constexpr unsigned DecoderVersion = 1;

void requireFormat(std::string_view format) {
    constexpr std::array<std::string_view,9> formats{"obj","glb","png","jpeg","webp","terrain","locations","native","recipe"};
    if (std::ranges::find(formats,format) == formats.end()) bad("Unsupported staged input format");
}

std::string contentId(std::span<const std::uint8_t> bytes) {
    return "sha256:" + contentFingerprint({reinterpret_cast<const char*>(bytes.data()),bytes.size()});
}

// Recipe exports include their already encoded input and command history.
// Keep this output within the 24 MiB live frame after base64 encoding.
std::size_t byteLimit(std::string_view format) {
    return format == "recipe" ? 16 * 1024 * 1024 : StagedInput::MaxBytes;
}

std::string encode(std::span<const std::uint8_t> bytes, std::string_view format) {
    if (bytes.empty() || bytes.size() > byteLimit(format)) bad("Invalid staged input size");
    const auto length = 4 * ((bytes.size() + 2) / 3);
    std::string output(length + 1, '\0');
    const auto size = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(output.data()),bytes.data(),
                                      static_cast<int>(bytes.size()));
    if (size != static_cast<int>(length)) bad("Could not encode the staged input");
    output.resize(length);
    return output;
}

std::vector<std::uint8_t> decode(const std::string& data, std::string_view format) {
    const auto maxLength = 4 * ((byteLimit(format) + 2) / 3);
    if (data.empty() || data.size() > maxLength || data.size() % 4) bad("Invalid staged input length");
    std::vector<std::uint8_t> bytes(3 * (data.size() / 4));
    const auto size = EVP_DecodeBlock(bytes.data(),reinterpret_cast<const unsigned char*>(data.data()),
                                      static_cast<int>(data.size()));
    if (size != static_cast<int>(bytes.size())) bad("Invalid staged input encoding");
    if (data.ends_with('=')) bytes.pop_back();
    if (data.ends_with("==")) bytes.pop_back();
    // Reject noncanonical padding, whitespace and ignored low bits.
    if (encode(bytes,format) != data) bad("Expected canonical base64 in staged input");
    return bytes;
}

struct SourceFile {
    int fd;
    ~SourceFile() { if (fd >= 0) ::close(fd); }
};

}

StagedInput StagedInput::load(const std::filesystem::path& path, std::string format) {
    if (path.empty() || path.native().find('\0') != std::string::npos) bad("Invalid import file path");
    if (format.empty()) {
        format = path.extension().string();
        if (format.starts_with('.')) format.erase(0,1);
        std::ranges::transform(format,format.begin(),[](unsigned char ch) { return char(std::tolower(ch)); });
        if (format == "jpg") format = "jpeg";
    }
    requireFormat(format);

    const SourceFile file{::open(path.c_str(),O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)};
    struct stat before{};
    if (file.fd < 0 || ::fstat(file.fd,&before) != 0 || !S_ISREG(before.st_mode))
        bad("Expected a readable, regular import file");
    if (before.st_size <= 0 || before.st_size > static_cast<off_t>(MaxBytes))
        bad("Import file must contain between 1 byte and 6 MiB");

    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(before.st_size));
    for (std::size_t offset = 0; offset < bytes.size();) {
        const auto count = ::read(file.fd,bytes.data()+offset,bytes.size()-offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) bad("Could not read the complete import file");
        offset += static_cast<std::size_t>(count);
    }
    struct stat after{};
    if (::fstat(file.fd,&after) != 0 || before.st_size != after.st_size ||
        before.st_mtim.tv_sec != after.st_mtim.tv_sec || before.st_mtim.tv_nsec != after.st_mtim.tv_nsec ||
        before.st_ctim.tv_sec != after.st_ctim.tv_sec || before.st_ctim.tv_nsec != after.st_ctim.tv_nsec)
        bad("The import file changed while being staged");
    return {std::move(format),std::move(bytes)};
}

StagedInput StagedInput::read(const Json& value) {
    recipe::keys(value,{"format","decoder_version","options","content_id","data"});
    if (value.size() != 5 || !value.at("format").is_string() || !value.at("data").is_string() ||
        !value.at("content_id").is_string()) bad("Invalid staged input descriptor");
    const auto& format = value.at("format").get_ref<const std::string&>();
    requireFormat(format);
    if (recipe::number<unsigned>(value.at("decoder_version")) != DecoderVersion)
        bad("Unsupported staged input decoder version");
    if (!value.at("options").is_object() || !value.at("options").empty())
        bad("Unsupported staged input options");
    auto bytes = decode(value.at("data").get_ref<const std::string&>(),format);
    if (value.at("content_id") != contentId(bytes)) bad("Staged input content ID mismatch");
    return {format,std::move(bytes)};
}

Json StagedInput::describe() const {
    requireFormat(format);
    auto data = encode(bytes,format);
    return {{"format",format},{"decoder_version",DecoderVersion},{"options",Json::object()},
            {"content_id",contentId(bytes)},{"data",std::move(data)}};
}

}
