#include "live/AssetActions.h"

#include <cerrno>
#include <system_error>
#include <unistd.h>

#include <nlohmann/json.hpp>

#include "command/StagedInput.h"
#include "session/Validation.h"

namespace eld::forge::live {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;

// Stage all members beside their destinations before publishing either one.
// A hard link installs a complete file without replacing an existing entry.
class OutputFile {
public:
    explicit OutputFile(const fs::path& path) : target_(path) {
        if (path.empty() || path.filename().empty() || path.native().find('\0') != std::string::npos)
            throw ForgeError(ErrorKind::Target,"Choose a file for the export");
        temporary_ = (path.parent_path() / ".forge-export-XXXXXX").string();
        fd_ = ::mkstemp(temporary_.data());
        if (fd_ < 0) throw std::system_error(errno,std::generic_category(),"Cannot stage export");
    }
    OutputFile(const OutputFile&) = delete;
    OutputFile& operator=(const OutputFile&) = delete;
    ~OutputFile() {
        if (fd_ >= 0) ::close(fd_);
        if (linked_ && !keep_) {
            std::error_code ec;
            if (fs::equivalent(target_,temporary_,ec)) ::unlink(target_.c_str());
        }
        ::unlink(temporary_.c_str());
    }

    void write(const StagedInput& input) {
        const auto& bytes = input.bytes;
        std::size_t offset = 0;
        while (offset < bytes.size()) {
            const auto n = ::write(fd_,bytes.data()+offset,bytes.size()-offset);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) throw std::system_error(errno,std::generic_category(),"Cannot write export");
            offset += n;
        }
        if (::fsync(fd_)) throw std::system_error(errno,std::generic_category(),"Cannot sync export");
    }
    void install() {
        if (::link(temporary_.c_str(),target_.c_str()) != 0)
            throw std::system_error(errno,std::generic_category(),"Choose a new output file");
        linked_ = true;
    }
    void keep() noexcept { keep_ = true; }

private:
    fs::path target_;
    std::string temporary_;
    int fd_ = -1;
    bool linked_ = false;
    bool keep_ = false;
};
}

Json prepareAssetAction(std::string action, std::string draft, Json args) {
    if (action == "import") {
        const auto family = args.at("family").get<std::string>();
        if (family == "region") {
            for (const auto* field : {"terrain","locations"}) {
                const auto path = args.at(field).get<std::string>();
                args[field] = StagedInput::load(path,field).describe();
            }
        } else {
            if (family != "texture" && family != "sprite" && family != "model")
                throw ForgeError(ErrorKind::Target,"Select a model, texture, sprite or region for import");
            const auto path = args.at("file").get<std::string>();
            args.erase("file");
            args["input"] = StagedInput::load(path).describe();
        }
    }
    return {{"op","asset"},{"action",std::move(action)},{"draft",std::move(draft)},
            {"arguments",std::move(args)}};
}

void writeAssetExport(const Json& response, const fs::path& file, const fs::path& locations) {
    if (!response.value("ok",false)) throw ForgeError(ErrorKind::Operation,"Asset export failed");
    const auto payload = StagedInput::read(response.at("output"));
    const bool pair = payload.format == "terrain";
    if (pair != response.contains("locations_output") || pair != !locations.empty())
        throw ForgeError(ErrorKind::Target,"A region export needs terrain and locations output paths");
    OutputFile primary(file);
    primary.write(payload);
    if (pair) {
        const auto second = StagedInput::read(response.at("locations_output"));
        if (second.format != "locations")
            throw ForgeError(ErrorKind::Target,"Expected native location data");
        OutputFile other(locations);
        other.write(second);
        primary.install();
        other.install();
        other.keep();
    } else primary.install();
    primary.keep();
}

}
