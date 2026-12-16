#pragma once

#include <algorithm>
#include <array>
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

#include "archive/ArchiveReader.h"
#include "archive/ArchiveWriter.h"
#include "cache/Cache.h"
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

    void refresh() const {
        std::lock_guard lock(mutex_);
        install(std::make_shared<const archive::Archive>(archive::ArchiveReader{}.read(config_, ArchiveId)));
    }

    // A composition root can distribute one immutable read to several Stores.
    void refresh(std::shared_ptr<const archive::Archive> snapshot, const cache::IndexEntry& basis) const {
        std::lock_guard lock(mutex_);
        const auto current = config_.find(ArchiveId);
        if (!current || current->indexEntry.size != basis.size ||
            current->indexEntry.firstSector != basis.firstSector) {
            // A write landed after the composition root took its snapshot.
            snapshot = std::make_shared<const archive::Archive>(archive::ArchiveReader{}.read(config_, ArchiveId));
        }
        install(std::move(snapshot));
    }

protected:
    // Capture exact member bytes from a shared archive read for staged dependency checks.
    static auto nativeTableBytes(const archive::Archive& source, std::string_view dataName, std::string_view indexName) {
        std::array<std::vector<std::uint8_t>, 2> bytes;
        if (const auto* member = source.find(dataName)) bytes[0] = member->payload;
        if (const auto* member = source.find(indexName)) bytes[1] = member->payload;
        return bytes;
    }

    IndexedDefinitionStore(const cache::Cache& cache, std::shared_ptr<const archive::Archive> snapshot,
                           std::string_view dataName, std::string_view indexName, std::string_view name)
        : config_(cache.open(cache::IndexId::Config)), dataName_(dataName),
          indexName_(indexName), name_(name), snapshot_(std::move(snapshot)) {}

private:
    struct Tables {
        std::shared_ptr<const archive::Archive> archive;
        std::span<const std::uint8_t> data;
        DefinitionIndex index;

        std::span<const std::uint8_t> record(std::uint16_t id) const {
            return index.record(id, data);
        }
    };

    // Comparisons use stored record bytes and retain unchanged definition owners.
    const Tables& currentTables() const {
        if (!snapshot_) {
            snapshot_ = std::make_shared<const archive::Archive>(
                archive::ArchiveReader{}.read(config_, ArchiveId));
        }
        if (!tables_ || snapshot_ != tables_->archive) {
            const auto& data = snapshot_->get(dataName_).payload;
            Tables next{snapshot_, data, DefinitionIndex(data, snapshot_->get(indexName_).payload, name_)};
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

    void install(std::shared_ptr<const archive::Archive> updated) const {
        if (updated && snapshot_ && updated->payload() == snapshot_->payload()) return;
        snapshot_ = std::move(updated);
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
        std::lock_guard lock(mutex_);
        const archive::ArchiveReader reader;
        const auto file = config_.get(ArchiveId);
        const auto original = reader.read(file);
        const auto& data = original.get(dataName_);
        const auto& index = original.get(indexName_);
        if (requested && expected) {
            const auto previous = DefinitionIndex(data.payload, index.payload, name_).record(*requested, data.payload);
            if (decode(previous, *requested) != *expected) throw cache::WriteConflict();
        }
        const DefinitionWriter editor;
        auto update = requested
            ? editor.replace(data.payload, index.payload, *requested, record)
            : editor.append(data.payload, index.payload, record);
        archive::ArchiveWriter writer(original);
        writer.replace(data.id, std::move(update.data));
        writer.replace(index.id, std::move(update.index));
        auto candidate = writer.serializePreservingMembers(original, archive::ArchiveReplacementCompression::Preserve);

        const auto verify = [&](const archive::Archive& source) {
            const auto& updated = source.get(dataName_).payload;
            const DefinitionIndex table(updated, source.get(indexName_).payload, name_);
            if (decode(table.record(update.id, updated), update.id) != definition) {
                throw std::runtime_error("Configuration archive readback differs from authored definition");
            }
        };
        verify(reader.read(candidate));
        const auto compression = reader.wrapperCompression(file);
        try {
            auto saved = std::make_shared<const archive::Archive>(
                reader.read(config_.replace(file, {std::move(candidate), compression})));
            verify(*saved);
            install(std::move(saved));
        } catch (...) {
            snapshot_.reset();
            throw;
        }
        return update.id;
    }

    static constexpr std::uint16_t ArchiveId = 2;
    cache::Store config_;
    std::string_view dataName_;
    std::string_view indexName_;
    std::string_view name_;
    mutable std::mutex mutex_;
    mutable std::shared_ptr<const archive::Archive> snapshot_;
    mutable std::optional<Tables> tables_;
    mutable std::unordered_map<std::uint16_t, std::shared_ptr<const Definition>> definitions_;
};

}
