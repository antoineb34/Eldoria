#pragma once

#include <unordered_map>

#include "definition/DefinitionArchive.h"
#include "definition/widget/WidgetDefinition.h"

namespace eld::interface {

class WidgetStore {
public:
    using DefinitionType = WidgetDefinition;

    explicit WidgetStore(const cache::Cache& cache);
    explicit WidgetStore(std::shared_ptr<definition::DefinitionArchive> archive);

    std::shared_ptr<const WidgetDefinition> read(std::uint16_t id) const;
    std::shared_ptr<const WidgetDefinition> find(std::uint16_t id) const;
    std::vector<std::uint16_t> listIds() const;
    bool contains(std::uint16_t id) const;
    std::size_t count() const;
    std::uint16_t create(const WidgetDefinition& value);
    void update(std::uint16_t id, const WidgetDefinition& value, const WidgetDefinition* expected = nullptr);
    void refresh() const;

private:
    void load() const;
    std::uint16_t write(std::optional<std::uint16_t> requested, const WidgetDefinition& value,
                        const WidgetDefinition* expected);

    std::shared_ptr<definition::DefinitionArchive> archive_;
    mutable std::mutex mutex_;
    mutable std::shared_ptr<const archive::Archive> snapshot_;
    mutable std::vector<std::uint16_t> ids_;
    mutable std::unordered_map<std::uint16_t, std::shared_ptr<const WidgetDefinition>> records_;
};

}
