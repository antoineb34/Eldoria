#pragma once

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace eld::elforge {

class AssetCatalog {
public:
    void open(const std::filesystem::path& path) {
        if (path_ == path)
            return;

        std::map<std::string, std::string> loaded;

        if (std::filesystem::exists(path)) {
            std::ifstream input(path);
            std::string key, alias;

            if (!input)
                throw std::runtime_error("Cannot read asset catalog");

            while (input >> std::quoted(key) >> std::quoted(alias))
                loaded[key] = alias;

            if (!input.eof())
                throw std::runtime_error("Invalid asset catalog");
        }

        aliases_ = std::move(loaded);
        path_ = path;
    }

    std::string alias(const std::string& key) const {
        const auto it = aliases_.find(key);
        return it == aliases_.end() ? "" : it->second;
    }

    void rename(const std::string& key, const std::string& value) {
        if (key.empty() || path_.empty())
            throw std::runtime_error("No catalog asset selected");

        auto updated = aliases_;

        if (value.empty())
            updated.erase(key);
        else
            updated[key] = value;

        auto temporary = path_;
        temporary += ".tmp";

        {
            std::ofstream output(temporary, std::ios::trunc);

            for (const auto& [id, name] : updated)
                output << std::quoted(id) << ' '
                       << std::quoted(name) << '\n';

            output.close();

            if (!output)
                throw std::runtime_error("Cannot save asset catalog");
        }

        std::filesystem::rename(temporary, path_);
        aliases_.swap(updated);
    }

    static std::string normalize(std::string text) {
        for (auto& c : text)
            c = static_cast<char>(
                std::tolower(static_cast<unsigned char>(c)));
        return text;
    }

private:
    std::filesystem::path path_;
    std::map<std::string, std::string> aliases_;
};

}
