#pragma once

#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "archive/ArchiveWriter.h"
#include "definition/DefinitionArchive.h"
#include "definition/DefinitionIndex.h"
#include "definition/DefinitionWriter.h"

namespace eld::definition {

template<class Definition, class Decoder, class Encoder>
class IndexedDefinitionStore {
public:
    using DefinitionType = Definition;

    std::shared_ptr<const Definition> read(std::uint16_t id) const {
        if (auto result = find(id)) {
            return result;
        }
        throw std::out_of_range("Definition ID " + std::to_string(id) + " is outside the index");
    }

    std::shared_ptr<const Definition> find(std::uint16_t id) const {
        std::lock_guard lock(mutex_);
        const auto& tables = currentTables();
        if (id >= tables.index.count()) {
            return {};
        }
        if (const auto found = definitions_.find(id); found != definitions_.end()) {
            return found->second;
        }
        return definitions_.emplace(id, std::make_shared<const Definition>(
            decode(tables.record(id), id))).first->second;
    }

    std::vector<std::uint16_t> listIds() const {
        std::vector<std::uint16_t> ids(count());
        std::iota(ids.begin(), ids.end(), 0);
        return ids;
    }

    bool contains(std::uint16_t id) const { return id < count(); }

    std::size_t count() const {
        std::lock_guard lock(mutex_);
        return currentTables().index.count();
    }

    std::uint16_t create(const Definition& definition) {
        return write(std::nullopt, definition, nullptr);
    }

    void update(std::uint16_t id, const Definition& definition, const Definition* expected = nullptr) {
        write(id, definition, expected);
    }

    void refresh() const { archive_->refresh(); }

protected:
    IndexedDefinitionStore(std::shared_ptr<DefinitionArchive> archive, std::string_view dataName,
                           std::string_view indexName, std::string_view name)
        : archive_(std::move(archive)), dataName_(dataName), indexName_(indexName), name_(name) {}

private:
    struct Tables {
        std::shared_ptr<const archive::Archive> archive;
        std::span<const std::uint8_t> data;
        DefinitionIndex index;

        std::span<const std::uint8_t> record(std::uint16_t id) const {
            return index.record(id, data);
        }
    };

    // Preserve decoded identities for records whose bytes did not change.
    const Tables& currentTables() const {
        auto source = archive_->snapshot();
        if (!tables_ || source != tables_->archive) {
            const auto& data = source->get(dataName_).payload;
            Tables next{source, data, DefinitionIndex(data, source->get(indexName_).payload, name_)};
            if (tables_) {
                std::erase_if(definitions_, [&](const auto& entry) {
                    return entry.first >= next.index.count() ||
                        !std::ranges::equal(tables_->record(entry.first), next.record(entry.first));
                });
            }
            tables_.emplace(std::move(next));
        }
        return *tables_;
    }

    Definition decode(std::span<const std::uint8_t> bytes, std::uint16_t id) const {
        try {
            return Decoder{}.decode(bytes);
        } catch (const std::exception& error) {
            throw std::runtime_error("Failed to decode " + std::string(name_) + " " +
                                     std::to_string(id) + ": " + error.what());
        }
    }

    std::uint16_t write(std::optional<std::uint16_t> requested, const Definition& definition,
                        const Definition* expected) {
        const auto record = Encoder{}.encode(definition);
        if (Decoder{}.decode(record) != definition) {
            throw std::invalid_argument("Definition cannot round-trip through its native codec");
        }
        std::uint16_t id = 0;
        archive_->publish([&](const archive::Archive& original) {
            const auto& data = original.get(dataName_);
            const auto& index = original.get(indexName_);
            if (requested) {
                const auto previous = DefinitionIndex(data.payload, index.payload, name_).record(*requested, data.payload);
                if (expected && decode(previous, *requested) != *expected) {
                    throw cache::WriteConflict();
                }
            }
            const DefinitionWriter editor;
            auto update = requested
                ? editor.replace(data.payload, index.payload, *requested, record)
                : editor.append(data.payload, index.payload, record);
            id = update.id;
            archive::ArchiveWriter writer(original);
            writer.replace(data.id, std::move(update.data));
            writer.replace(index.id, std::move(update.index));
            return writer.serializePreservingMembers(original, archive::ArchiveReplacementCompression::Preserve);
        }, [&](const archive::Archive& source) {
            const auto& data = source.get(dataName_).payload;
            const DefinitionIndex index(data, source.get(indexName_).payload, name_);
            if (decode(index.record(id, data), id) != definition) {
                throw std::runtime_error("Configuration archive readback differs from authored definition");
            }
        });
        return id;
    }

    std::shared_ptr<DefinitionArchive> archive_;
    std::string_view dataName_;
    std::string_view indexName_;
    std::string_view name_;
    mutable std::mutex mutex_;
    mutable std::optional<Tables> tables_;
    mutable std::unordered_map<std::uint16_t, std::shared_ptr<const Definition>> definitions_;
};

}
