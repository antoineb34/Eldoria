#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>
#include <nlohmann/json.hpp>

#include "image/RgbaImage.h"

namespace eld::elforge {

// Shared with Studio's art/board.py. Index and images are outside the engine,
// project, native cache and live host's private state.
class ReferenceLibrary {
public:
    explicit ReferenceLibrary(std::filesystem::path root);
    static std::filesystem::path defaultRoot();
    const std::filesystem::path& root() const { return root_; }
    const nlohmann::json& records() const { return data_.at("records"); }
    const nlohmann::json* find(const std::string& id) const;
    std::vector<std::string> search(std::string terms, std::string_view status) const;
    void refresh();
    graphics::RgbaImage image(const std::string& id) const;
    std::string add(const std::filesystem::path& sourceFile, const std::string& title,
                    const std::string& source, const std::string& camera, const std::string& notes,
                    const std::string& tags, const std::string& variant,
                    const std::string& asset = {}, const std::filesystem::path& recipe = {});
    void review(const std::string& id, const std::string& status, const std::string& notes);
    std::filesystem::path cameraPath(std::string_view name) const;
    void saveCamera(std::string_view name, const nlohmann::json& spec) const;
    nlohmann::json loadCamera(std::string_view name) const;

private:
    std::filesystem::path root_;
    nlohmann::json data_;
    std::map<std::string,std::size_t> byId_;
    std::vector<std::string> searchText_;
    void display(nlohmann::json data);
    nlohmann::json read() const;
    void store(nlohmann::json data);
};

}
