#include "diagnostics/Export.h"

#include <algorithm>
#include <fstream>
#include <span>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <fcntl.h>
#include <linux/fs.h>

#include "capture/SceneCapture.h"
#include "diagnostics/Privacy.h"
#include "image/PngReader.h"
#include "image/PngWriter.h"

namespace eld::forge::diagnostics {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;

std::string read(const fs::path& path, std::size_t limit) {
    if (!fs::is_regular_file(path)) throw std::invalid_argument("Expected a regular diagnostic attachment");
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size <= 0 || static_cast<std::size_t>(size) > limit) throw std::invalid_argument("Invalid diagnostic attachment size");
    std::string bytes(static_cast<std::size_t>(size), '\0');
    if (!file.seekg(0) || !file.read(bytes.data(), size)) throw std::runtime_error("Cannot read diagnostic attachment");
    return bytes;
}

void write(const fs::path& path, std::string_view bytes) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()))) {
        throw std::runtime_error("Cannot write diagnostic export");
    }
}

void writeJson(const fs::path& path, const Json& data) {
    write(path,data.dump(2) + '\n');
}

class ExportDirectory {
public:
    explicit ExportDirectory(fs::path output)
        : output_(std::move(output)), temporary_(output_.parent_path() / (".forge-diagnostics-" + randomId())) {
        if (::mkdir(temporary_.c_str(), 0700) != 0) throw std::runtime_error("Cannot create diagnostic export staging directory");
    }
    ~ExportDirectory() { std::error_code ignored; fs::remove_all(temporary_, ignored); }
    const fs::path& path() const { return temporary_; }
    void commit() const {
        if (::syscall(SYS_renameat2, AT_FDCWD, temporary_.c_str(), AT_FDCWD, output_.c_str(), RENAME_NOREPLACE) != 0) {
            throw std::runtime_error("Cannot install diagnostic export at the requested new directory");
        }
    }

private:
    fs::path output_;
    fs::path temporary_;
};

}

void exportDiagnostics(const Snapshot& snapshot, const std::vector<Json>& events,
                       const Json& report, const ExportOptions& options) {
    if (options.screenshots.size() > 12 || options.recipes.size() > 12) {
        throw std::invalid_argument("A diagnostic export accepts up to twelve screenshots and twelve recipes");
    }
    const ExportDirectory output(fs::absolute(options.directory).lexically_normal());
    const auto& root = output.path();
    Json manifest{{"format","eldoria.forge.diagnostic-export"},{"version",1},{"event_version",EventVersion},
        {"session",snapshot.session},{"exported_at_ms",timestampMs()},{"events",events.size()},
        {"storage",{{"files",snapshot.files},{"bytes",snapshot.bytes},{"skipped_records",snapshot.skippedRecords},
                    {"expired_records",snapshot.expiredRecords}}},
        {"files",{"report.md","report.json","events.jsonl","agents.json","commands.json","errors.json","performance.json",
                  "timeline.jsonl","project.json"}},{"screenshots",Json::array()},{"recipes",Json::array()}};

    write(root / "report.md", renderReport(report));
    writeJson(root / "report.json", report);
    writeJson(root / "agents.json", report.at("agents"));
    writeJson(root / "commands.json", {{"accepted",report.at("commands")},{"rejected",report.at("rejected_commands")}});
    writeJson(root / "performance.json", report.at("performance"));
    writeJson(root / "project.json", {{"builds",report.at("builds")},{"context",report.at("project_context")}});
    auto errors = Json::array();
    {
        std::ofstream history(root / "events.jsonl");
        std::ofstream timeline(root / "timeline.jsonl");
        for (const auto& event : events) {
            history << event.dump() << '\n';
            const auto kind = event.value("kind","");
            if (kind == "operation" || kind == "queue" || kind == "lifecycle") {
                Json entry = Json::object();
                for (const auto key : {"timestamp_ms","operation_id","correlation_id","agent","source","category","command",
                                       "target","kind","status","duration_us","execution_us","queue_wait_us","draft_revision","job"}) {
                    if (event.contains(key)) entry[key] = event.at(key);
                }
                timeline << entry.dump() << '\n';
            }
            if (event.value("status","") == "error") {
                errors.push_back({{"timestamp_ms",event.at("timestamp_ms")},{"operation_id",event.at("operation_id")},
                    {"agent",event.value("agent","")},{"target",event.value("target","")},{"command",event.value("command","")},
                    {"error",event.value("error",Json{{"category","socket"},{"message","Socket communication failed"}})}});
            }
        }
        history.close();
        timeline.close();
        if (!history || !timeline) throw std::runtime_error("Cannot write diagnostic history");
    }
    writeJson(root / "errors.json", {{"counts",report.at("errors")},{"events",std::move(errors)}});

    for (const auto& item : options.screenshots) {
        const auto found = std::ranges::find_if(events, [&](const Json& event) {
            return event.value("kind","") == "operation" && event.value("category","") == "capture" &&
                event.value("status","") == "ok" && event.at("operation_id") == item.operation &&
                event.contains("result") && event["result"].contains("color_sha256");
        });
        if (found == events.end()) throw std::invalid_argument("Screenshot needs a selected successful capture operation ID");
        const auto input = read(item.file, 24 * 1024 * 1024);
        const auto png = graphics::PngReader{}.read(std::span{
            reinterpret_cast<const std::uint8_t*>(input.data()), input.size()});
        const auto rgba = png.bytes();
        if (contentFingerprint({reinterpret_cast<const char*>(rgba.data()),rgba.size()}) != found->at("result").at("color_sha256").get_ref<const std::string&>()) {
            throw std::invalid_argument("Screenshot pixels differ from the selected capture");
        }
        const auto bytes = graphics::PngWriter{}.encode(png);
        const auto name = "capture-" + std::to_string(manifest["screenshots"].size()+1) + ".png";
        write(root / name, {reinterpret_cast<const char*>(bytes.data()), bytes.size()});
        manifest["screenshots"].push_back({{"file",name},{"operation_id",item.operation},{"width",png.width},
            {"height",png.height},{"metadata",found->at("result").value("capture",Json::object())},
            {"parameters",found->value("parameters",Json::object())}});
    }
    for (const auto& file : options.recipes) {
        const auto recipe = sanitizedRecipe(Json::parse(read(file, 8 * 1024 * 1024), [](int depth, auto, auto&) {
            if (depth > 32) throw std::invalid_argument("Diagnostic recipe nesting limit exceeded");
            return true;
        }));
        const auto name = "recipe-" + std::to_string(manifest["recipes"].size()+1) + ".json";
        writeJson(root / name, recipe);
        manifest["recipes"].push_back({{"file",name},{"kind","sanitized-excerpt"}});
    }
    writeJson(root / "manifest.json", manifest);
    output.commit();
}

}
