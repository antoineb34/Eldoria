#pragma once

#include <filesystem>
#include <memory>
#include <span>
#include <vector>

namespace eld::asset { class Assets; }

namespace eld::app::editor
{
    struct AssetKey;
    class CommitHistory;
    class Document;

    class Project
    {
    public:
        explicit Project(const std::filesystem::path& baseCache);
        ~Project();

        Project(const Project&) = delete;
        Project& operator=(const Project&) = delete;

        const std::filesystem::path& baseCache() const;
        const std::vector<std::filesystem::path>& importSources() const;
        void addImportSource(const std::filesystem::path& cache);

        // Resolve working edits first, then committed changes, then the base.
        const asset::Assets& assets() const;

        // Opening the same asset twice returns the same document.
        Document& openDocument(const AssetKey& key);
        Document* findDocument(const AssetKey& key);
        const std::vector<std::unique_ptr<Document>>& documents() const;
        bool closeDocument(Document& document);

        void commit(std::span<Document* const> documents);
        const CommitHistory& history() const;

    private:
        std::filesystem::path baseCache_;
        std::vector<std::filesystem::path> importSources_;

        std::unique_ptr<CommitHistory> history_;
        std::unique_ptr<asset::Assets> assets_;
        std::vector<std::unique_ptr<Document>> documents_;
    };
}
