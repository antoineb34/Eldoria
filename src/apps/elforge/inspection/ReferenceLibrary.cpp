#include "inspection/ReferenceLibrary.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <fcntl.h>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>
#include <sys/file.h>
#include <unistd.h>

#include "capture/SceneCapture.h"
#include "explorer/raw/BinaryExport.h"
#include "image/JpegReader.h"
#include "image/PngReader.h"
#include "image/WebpReader.h"

namespace eld::elforge {
namespace {
namespace fs = std::filesystem;
using Json = nlohmann::json;
constexpr auto Format = "eldoria.studio.references.v1";
constexpr std::size_t ImageLimit = 32 * 1024 * 1024;
constexpr std::size_t IndexLimit = 16 * 1024 * 1024;

class BoardLock {
public:
    explicit BoardLock(const fs::path& directory) {
        fd_ = ::open((directory/".lock").c_str(), O_CREAT|O_RDWR|O_NOFOLLOW|O_CLOEXEC, 0600);
        if (fd_ < 0 || ::flock(fd_,LOCK_EX|LOCK_NB)) {
            if (fd_ >= 0) ::close(fd_);
            throw std::runtime_error("Board busy or inaccessible. Refresh and retry.");
        }
    }
    ~BoardLock() { ::close(fd_); }
    BoardLock(const BoardLock&) = delete;
    BoardLock& operator=(const BoardLock&) = delete;
private:
    int fd_;
};

fs::path directory(const fs::path& root, const char* a, const char* b, bool create = false) {
    if (!fs::is_regular_file(root/".studio/install.json"))
        throw std::runtime_error("Choose an installed Studio folder under References.");
    auto folder = root;
    for (const auto* part : {a,b}) {
        folder /= part;
        if (fs::is_symlink(folder)) throw std::runtime_error("Use a real Studio folder, without linked subfolders.");
        if (create) fs::create_directory(folder);
        if (!fs::is_directory(folder)) throw std::runtime_error("Missing " + folder.string());
    }
    return folder;
}

fs::path board(const fs::path& root) {
    const auto path = directory(root, "references", "board", true);
    if (fs::is_symlink(path/"images")) throw std::runtime_error("Images must be stored inside the board.");
    return path;
}

std::string contents(const fs::path& path, std::size_t limit) {
    if (fs::is_symlink(path) || !fs::is_regular_file(path))
        throw std::runtime_error("Missing or invalid file " + path.string());
    std::ifstream in(path,std::ios::binary|std::ios::ate);
    const auto size = in.tellg();
    if (size <= 0 || size > static_cast<std::streamoff>(limit)) throw std::runtime_error("Invalid file size");
    std::string result(static_cast<std::size_t>(size),'\0');
    if (!in.seekg(0) || !in.read(result.data(),size)) throw std::runtime_error("Cannot read file");
    return result;
}

std::span<const std::uint8_t> asBytes(const std::string& bytes) {
    return {reinterpret_cast<const std::uint8_t*>(bytes.data()),bytes.size()};
}

graphics::RgbaImage decode(const std::string& bytes, const std::string& ext) {
    if (ext == ".png") return graphics::PngReader{}.read(asBytes(bytes));
    if (ext == ".jpg") return graphics::JpegReader{}.read(asBytes(bytes));
    if (ext == ".webp") return graphics::WebpReader{}.read(asBytes(bytes));
    throw std::runtime_error("Choose a PNG, JPEG or WebP");
}

bool validStatus(const std::string& status) {
    return status == "revision" || status == "study" || status == "approved";
}

std::string lower(std::string value) {
    std::ranges::transform(value,value.begin(),[](unsigned char c){return char(std::tolower(c));});
    return value;
}
bool blank(const std::string& text) { return text.find_first_not_of(" \t\r\n") == std::string::npos; }
}

ReferenceLibrary::ReferenceLibrary(fs::path root) : root_(std::move(root)), data_({{"format",Format},{"records",Json::array()}}) {}

fs::path ReferenceLibrary::defaultRoot() {
    if (const auto* dir = std::getenv("ELDORIA_WORLDBUILDING_DIR"); dir && *dir) return dir;
    const auto* home = std::getenv("HOME");
    if (!home) return {};
    const auto studio = fs::path(home)/"Eldoria-Worldbuilding-89";
    std::error_code ignored;
    return fs::is_regular_file(studio/".studio/install.json",ignored) ? studio : fs::path(home)/"Eldoria-Worldbuilding";
}

Json ReferenceLibrary::read() const {
    const auto path = board(root_)/"index.json";
    auto data = Json::parse(contents(path,IndexLimit));
    if (data.at("format") != Format || !data.at("records").is_array())
        throw std::runtime_error("Unknown Studio board format");
    std::set<std::string> keys;
    for (const auto& record : data.at("records")) {
        for (const auto* field : {"id","image","title","camera","asset","notes","variant","recipe","source","status"})
            if (!record.at(field).is_string()) throw std::runtime_error("Invalid board text");
        const std::string name = record.at("image");
        if (name.find_first_not_of("abcdef0123456789") != 64 ||
            (name.substr(64) != ".png" && name.substr(64) != ".jpg" && name.substr(64) != ".webp"))
            throw std::runtime_error("Invalid image filename in index");
        if (!keys.insert(record.at("id").get<std::string>()).second || !record.at("reviews").is_array()
            || !record.at("tags").is_array() || !validStatus(record.at("status")))
            throw std::runtime_error("Invalid reference record");
        for (const auto& tag : record.at("tags"))
            if (!tag.is_string()) throw std::runtime_error("Invalid reference tag");
        for (const auto& review : record.at("reviews"))
            if (!review.at("notes").is_string() || !review.at("at").is_string() || !review.at("status").is_string())
                throw std::runtime_error("Invalid review");
    }
    return data;
}

void ReferenceLibrary::display(Json data) {
    data_ = std::move(data);
    byId_.clear();
    searchText_.clear();
    for (const auto& record : records()) {
        byId_.emplace(record.at("id").get<std::string>(),searchText_.size());
        auto values = Json::array();
        for (const auto& value : record) values.push_back(value);
        searchText_.push_back(lower(values.dump()));
    }
}

void ReferenceLibrary::refresh() {
    if (!fs::exists(board(root_)/"index.json"))
        throw std::runtime_error("No index yet. Run python3 art/board.py find in Studio, then refresh.");
    display(read());
}

const Json* ReferenceLibrary::find(const std::string& id) const {
    const auto it = byId_.find(id);
    return it==byId_.end() ? nullptr : &records().at(it->second);
}

std::vector<std::string> ReferenceLibrary::search(std::string terms, std::string_view status) const {
    std::vector<std::string> matches, words;
    std::istringstream input(lower(terms));
    for (std::string word; input >> word;) words.push_back(word);
    for (std::size_t i=0; i<records().size(); ++i) {
        const auto& record = records().at(i);
        if (!status.empty() && record.at("status") != status) continue;
        if (std::ranges::all_of(words,[&](const auto& word){ return searchText_[i].find(word)!=std::string::npos; }))
            matches.push_back(record.at("id"));
    }
    return matches;
}

graphics::RgbaImage ReferenceLibrary::image(const std::string& id) const {
    const auto* record = find(id);
    if (!record) throw std::runtime_error("Unknown reference");
    const std::string name = record->at("image");
    const auto bytes = contents(board(root_)/"images"/name,ImageLimit);
    if (!name.starts_with(forge::contentFingerprint(bytes)))
        throw std::runtime_error("Image no longer matches its stored fingerprint");
    return decode(bytes,name.substr(64));
}

void ReferenceLibrary::store(Json data) {
    const auto folder = board(root_);
    const auto bytes = data.dump(2) + '\n';
    if (bytes.size() > IndexLimit) throw std::runtime_error("Board exceeds the 16 MiB editor limit");
    auto path = folder/("index." + std::to_string(::getpid()) + ".tmp");
    writeNewBinaryFile(path,asBytes(bytes));
    try { fs::rename(path,folder/"index.json"); }
    catch (...) { std::error_code ignored; fs::remove(path,ignored); throw; }
    display(std::move(data));
}

std::string ReferenceLibrary::add(const fs::path& file, const std::string& title, const std::string& source,
                                  const std::string& camera, const std::string& notes, const std::string& tags,
                                  const std::string& variant, const std::string& asset, const fs::path& recipe) {
    if (blank(title) || blank(source) || blank(camera) || blank(tags) || blank(notes))
        throw std::runtime_error("Fill in the title, source, camera, tags and notes.");
    std::string relative;
    if (!recipe.empty()) {
        const auto candidate = fs::canonical(root_/recipe);
        const auto local = candidate.lexically_relative(fs::canonical(root_));
        if (local.empty() || *local.begin()==".." || !fs::is_regular_file(candidate))
            throw std::runtime_error("Choose an existing recipe inside Studio.");
        relative = local.string();
    }
    auto ext = lower(file.extension().string());
    if (ext == ".jpeg") ext = ".jpg";
    auto bytes = contents(file.is_absolute() ? file : root_/file,ImageLimit);
    (void)decode(bytes,ext);
    const auto filename = forge::contentFingerprint(bytes) + ext;
    const auto folder = board(root_);
    BoardLock guard(folder);
    auto data = read();
    auto& list = data.at("records");
    if (!variant.empty() && !std::ranges::any_of(list,[&](const Json& r){return r.at("id")==variant;}))
        throw std::runtime_error("Comparison reference no longer exists");
    std::istringstream parts(tags);
    std::vector<std::string> labels;
    for (std::string tag; std::getline(parts,tag,',');) {
        if (blank(tag)) continue;
        const auto begin = tag.find_first_not_of(" \t\r\n");
        tag = lower(tag.substr(begin,tag.find_last_not_of(" \t\r\n")-begin+1));
        if (std::ranges::find(labels,tag)==labels.end()) labels.push_back(tag);
    }
    if (labels.empty()) throw std::runtime_error("Supply one or more tags.");
    std::ostringstream key;
    key << "ref-" << std::setw(4) << std::setfill('0') << list.size()+1;
    if (std::ranges::any_of(list,[&](const Json& item){return item.at("id")==key.str();}))
        throw std::runtime_error("Invalid reference numbering");
    fs::create_directory(folder/"images");
    const auto dest = folder/"images"/filename;
    if (!fs::exists(dest)) writeNewBinaryFile(dest,asBytes(bytes));
    else if (contents(dest,ImageLimit)!=bytes) throw std::runtime_error("Board image differs");
    list.insert(list.begin(),Json{{"id",key.str()},{"title",title},{"image",filename},{"source",source},
        {"tags",labels},{"camera",camera},{"variant",variant},{"notes",notes},{"status","study"},
        {"asset",asset},{"recipe",relative},{"reviews",Json::array()}});
    store(std::move(data));
    return key.str();
}

void ReferenceLibrary::review(const std::string& id, const std::string& status, const std::string& notes) {
    if (!validStatus(status) || blank(notes)) throw std::runtime_error("A review needs a status and notes.");
    BoardLock guard(board(root_));
    auto data = read();
    for (auto& item : data.at("records")) {
        if (item.at("id") != id) continue;
        const auto* shown = find(id);
        if (!shown || *shown != item) throw std::runtime_error("Reference changed. Refresh it before reviewing.");
        const auto now = std::time(nullptr);
        std::tm utc{};
        ::gmtime_r(&now,&utc);
        std::ostringstream when;
        when << std::put_time(&utc,"%FT%TZ");
        item.at("reviews").push_back({{"status",status},{"notes",notes},{"at",when.str()}});
        item["status"] = status;
        store(std::move(data));
        return;
    }
    throw std::runtime_error("Reference no longer exists");
}

fs::path ReferenceLibrary::cameraPath(std::string_view name) const {
    if (name.empty() || name.size()>64 || name.find_first_not_of(
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")!=std::string_view::npos)
        throw std::runtime_error("Use a camera name with letters, digits, hyphens or underscores.");
    return directory(root_,"work","cameras",true)/(std::string(name)+".json");
}

void ReferenceLibrary::saveCamera(std::string_view name,const Json& spec) const {
    const auto path = cameraPath(name);
    if (fs::exists(path)) throw std::runtime_error("Camera already exists. Choose a new name.");
    writeNewBinaryFile(path,asBytes(spec.dump(2)+"\n"));
}

Json ReferenceLibrary::loadCamera(std::string_view name) const {
    return Json::parse(contents(cameraPath(name),64*1024));
}

}
