#include "definition/widget/WidgetStore.h"

#include <algorithm>

#include "archive/ArchiveWriter.h"
#include "binary/ByteWriter.h"
#include "definition/widget/WidgetDecoder.h"
#include "definition/widget/WidgetEncoder.h"

namespace eld::interface {

WidgetStore::WidgetStore(const cache::Cache& cache)
    : WidgetStore(std::make_shared<definition::DefinitionArchive>(cache, 3)) {}

WidgetStore::WidgetStore(std::shared_ptr<definition::DefinitionArchive> archive)
    : archive_(std::move(archive)) {}

void WidgetStore::load() const {
    auto latest = archive_->snapshot();
    if (latest == snapshot_) return;

    auto table = WidgetDecoder{}.decode(latest->get("data").payload);
    std::vector<std::uint16_t> ids;
    std::unordered_map<std::uint16_t, std::shared_ptr<const WidgetDefinition>> records;
    for (auto& record : table.records) {
        const auto id = record.definition.id;
        const auto found = records_.find(id);
        ids.push_back(id);
        if (found != records_.end() && *found->second == record.definition) {
            records.emplace(id, found->second);
        } else {
            records.emplace(id, std::make_shared<const WidgetDefinition>(std::move(record.definition)));
        }
    }
    ids_ = std::move(ids);
    records_ = std::move(records);
    snapshot_ = std::move(latest);
}

std::shared_ptr<const WidgetDefinition> WidgetStore::read(std::uint16_t id) const {
    if (auto value = find(id)) return value;
    throw std::out_of_range("Interface widget does not exist");
}

std::shared_ptr<const WidgetDefinition> WidgetStore::find(std::uint16_t id) const {
    std::lock_guard lock(mutex_);
    load();
    const auto found = records_.find(id);
    return found == records_.end() ? nullptr : found->second;
}

std::vector<std::uint16_t> WidgetStore::listIds() const {
    std::lock_guard lock(mutex_);
    load();
    return ids_;
}

bool WidgetStore::contains(std::uint16_t id) const { return static_cast<bool>(find(id)); }

std::size_t WidgetStore::count() const {
    std::lock_guard lock(mutex_);
    load();
    return records_.size();
}

void WidgetStore::refresh() const { archive_->refresh(); }

std::uint16_t WidgetStore::create(const WidgetDefinition& value) {
    return write(std::nullopt, value, nullptr);
}

void WidgetStore::update(std::uint16_t id, const WidgetDefinition& value, const WidgetDefinition* expected) {
    write(id, value, expected);
}

std::uint16_t WidgetStore::write(std::optional<std::uint16_t> requested, const WidgetDefinition& value,
                                 const WidgetDefinition* expected) {
    const auto body = WidgetEncoder{}.encode(value);
    auto authored = value;
    archive_->publish([&](const archive::Archive& archive) {
        const auto& member = archive.get("data");
        const auto table = WidgetDecoder{}.decode(member.payload);
        binary::ByteWriter data(member.payload);
        if (requested) {
            const auto found = std::ranges::find_if(table.records, [&](const WidgetRecord& record) {
                return record.definition.id == *requested;
            });
            if (found == table.records.end()) throw std::out_of_range("Interface widget does not exist");
            if (expected && found->definition != *expected) throw cache::WriteConflict();
            if (found->definition.parentId != authored.parentId) {
                throw std::invalid_argument("Updating a widget cannot change its native parent group");
            }
            authored.id = *requested;
            data.replaceBytes(found->bodyOffset, found->bodySize, body);
        } else {
            if (table.capacity == 65535) throw std::out_of_range("Widget table has no free ID");
            authored.id = table.capacity;
            const auto lastParent = table.records.empty() ? std::nullopt : table.records.back().definition.parentId;
            binary::ByteWriter record;
            if (authored.parentId && authored.parentId != lastParent) {
                record.writeU16(65535);
                record.writeU16(*authored.parentId);
            }
            record.writeU16(authored.id);
            record.writeBytes(body);
            // Parentless records precede all explicit parent groups.
            const auto offset = !authored.parentId && lastParent ? sizeof(std::uint16_t) : data.size();
            data.insertBytes(offset, record.data());
            data.setU16(0, static_cast<std::uint16_t>(table.capacity + 1));
        }
        archive::ArchiveWriter writer(archive);
        writer.replace(member.id, data.takeData());
        return writer.serializePreservingMembers(archive, archive::ArchiveReplacementCompression::Preserve);
    }, [&](const archive::Archive& archive) {
        const auto table = WidgetDecoder{}.decode(archive.get("data").payload);
        const auto found = std::ranges::find_if(table.records, [&](const WidgetRecord& record) {
            return record.definition.id == authored.id;
        });
        if (found == table.records.end() || found->definition.parentId != authored.parentId ||
            !std::ranges::equal(WidgetEncoder{}.encode(found->definition), body)) {
            throw std::runtime_error("Published widget differs from authored definition");
        }
    });
    return authored.id;
}

}
