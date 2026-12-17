#include <cstdlib>
#include <iostream>

#include <catch2/catch_test_macros.hpp>

#include "archive/ArchiveReader.h"
#include "definition/floor/FloorStore.h"
#include "definition/identity_kit/IdentityKitStore.h"
#include "definition/item/ItemStore.h"
#include "definition/location/LocationStore.h"
#include "definition/message/MessageStore.h"
#include "definition/message_animation/MessageAnimationStore.h"
#include "definition/npc/NpcStore.h"
#include "definition/parameter/ParameterStore.h"
#include "definition/sequence/SequenceStore.h"
#include "definition/spot_animation/SpotAnimationStore.h"
#include "definition/varbit/VarbitStore.h"
#include "definition/varp/VarpStore.h"
#include "widget/WidgetDecoder.h"
#include "widget/WidgetEncoder.h"
#include "widget/WidgetStore.h"

namespace {

template<class Store, class Decoder, class Encoder>
std::size_t checkTable(const Store& store, Decoder decoder, Encoder encoder,
                       const eld::archive::Archive& archive, const char* sourceName, const char* indexName) {
    const auto& data = archive.get(sourceName).payload;
    const eld::definition::DefinitionIndex index(data, archive.get(indexName).payload, sourceName);
    const auto ids = store.listIds();
    REQUIRE(store.count() == index.count());
    REQUIRE(ids.size() == index.count());
    for (std::size_t id = 0; id < ids.size(); ++id) {
        CAPTURE(sourceName, id);
        REQUIRE(ids[id] == id);
        const auto bytes = index.record(ids[id], data);
        eld::binary::BinaryLayout layout;
        const auto native = decoder.decode(bytes, &layout);

        REQUIRE(layout.covers(bytes.size()));
        REQUIRE_FALSE(layout.sections().empty());

        for (const auto& section : layout.sections()) {
            CHECK_FALSE(section.name.empty());
            CHECK(section.name.starts_with(
                std::to_string(bytes[section.offset]) + " - "));
        }

        CHECK(layout.sections().back().size == 1);
        CHECK(bytes[layout.sections().back().offset] == 0);
        CHECK(decoder.decode(bytes) == native);
        const auto authored = encoder.encode(native);
        CHECK(decoder.decode(authored) == native);
        CHECK(encoder.encode(decoder.decode(authored)) == authored);
        const auto snapshot = store.read(ids[id]);
        CHECK(*snapshot == native);
        CHECK(store.find(ids[id]) == snapshot);
    }
    std::cout << sourceName << " " << ids.size() << '\n';
    return ids.size();
}

}

TEST_CASE("All indexed configuration definitions round trip on the native cache",
          "[definition-codec][cache-fixture]") {
    const auto* path = std::getenv("ELDORIA_ASSET_TEST_CACHE");
    if (!path || !*path) SKIP("Set ELDORIA_ASSET_TEST_CACHE to the native review cache");
    const eld::cache::Cache cache(path);
    const auto source = std::make_shared<const eld::archive::Archive>(
        eld::archive::ArchiveReader{}.read(cache.open(eld::cache::IndexId::Config), 2));
    const auto& archive = *source;
    std::size_t count = 0;
    count += checkTable(eld::floor::FloorStore(cache, source), eld::floor::FloorDecoder{},
                        eld::floor::FloorEncoder{}, archive, "flo.dat", "flo.idx");
    count += checkTable(eld::identity_kit::IdentityKitStore(cache, source), eld::identity_kit::IdentityKitDecoder{},
                        eld::identity_kit::IdentityKitEncoder{}, archive, "idk.dat", "idk.idx");
    count += checkTable(eld::item::ItemStore(cache, source), eld::item::ItemDecoder{},
                        eld::item::ItemEncoder{}, archive, "obj.dat", "obj.idx");
    count += checkTable(eld::location::LocationStore(cache, source), eld::location::LocationDecoder{},
                        eld::location::LocationEncoder{}, archive, "loc.dat", "loc.idx");
    count += checkTable(eld::message::MessageStore(cache, source), eld::message::MessageDecoder{},
                        eld::message::MessageEncoder{}, archive, "mes.dat", "mes.idx");
    count += checkTable(eld::message_animation::MessageAnimationStore(cache, source), eld::message_animation::MessageAnimationDecoder{},
                        eld::message_animation::MessageAnimationEncoder{}, archive, "mesanim.dat", "mesanim.idx");
    count += checkTable(eld::npc::NpcStore(cache, source), eld::npc::NpcDecoder{},
                        eld::npc::NpcEncoder{}, archive, "npc.dat", "npc.idx");
    count += checkTable(eld::parameter::ParameterStore(cache, source), eld::parameter::ParameterDecoder{},
                        eld::parameter::ParameterEncoder{}, archive, "param.dat", "param.idx");
    count += checkTable(eld::sequence::SequenceStore(cache, source), eld::sequence::SequenceDecoder{},
                        eld::sequence::SequenceEncoder{}, archive, "seq.dat", "seq.idx");
    count += checkTable(eld::spot_animation::SpotAnimationStore(cache, source), eld::spot_animation::SpotAnimationDecoder{},
                        eld::spot_animation::SpotAnimationEncoder{}, archive, "spotanim.dat", "spotanim.idx");
    count += checkTable(eld::varbit::VarbitStore(cache, source), eld::varbit::VarbitDecoder{},
                        eld::varbit::VarbitEncoder{}, archive, "varbit.dat", "varbit.idx");
    count += checkTable(eld::varp::VarpStore(cache, source), eld::varp::VarpDecoder{},
                        eld::varp::VarpEncoder{}, archive, "varp.dat", "varp.idx");
    std::cout << "Total indexed definitions " << count << '\n';
}

TEST_CASE("Definition encoders reject invalid authoring fields", "[definition-codec]") {
    eld::item::ItemDefinition item;
    item.inventoryModelId = 65535;
    CHECK_THROWS_AS(eld::item::ItemEncoder{}.encode(item), std::invalid_argument);
    item.inventoryModelId.reset();
    item.name = "bad\nname";
    CHECK_THROWS_AS(eld::item::ItemEncoder{}.encode(item), std::invalid_argument);
    item.name = "Sample";
    item.groundActions[0] = "hidden";
    CHECK_THROWS_AS(eld::item::ItemEncoder{}.encode(item), std::invalid_argument);

    eld::identity_kit::IdentityKitDefinition kit;
    kit.modelIds.resize(256);
    CHECK_THROWS_AS(eld::identity_kit::IdentityKitEncoder{}.encode(kit), std::invalid_argument);

    eld::npc::NpcDefinition npc;
    npc.morphIds = {42};
    npc.hasMorphFallback = true;
    CHECK_THROWS_AS(eld::npc::NpcEncoder{}.encode(npc), std::invalid_argument);
    npc.morphIds.push_back(5);
    CHECK(eld::npc::NpcDecoder{}.decode(eld::npc::NpcEncoder{}.encode(npc)) == npc);

    eld::varbit::VarbitDefinition bit;
    bit.mostSignificantBit = 2;
    CHECK_THROWS_AS(eld::varbit::VarbitEncoder{}.encode(bit), std::invalid_argument);
    eld::varp::VarpDefinition varp;
    varp.mode = 1;
    CHECK_THROWS_AS(eld::varp::VarpEncoder{}.encode(varp), std::invalid_argument);
    CHECK_THROWS_AS(eld::parameter::ParameterEncoder{}.encode({.defaultString = "bad\ntext"}), std::invalid_argument);
}


TEST_CASE("Native widget records retain their fields and wire group context",
          "[definition-codec][cache-fixture]") {
    const auto* path = std::getenv("ELDORIA_ASSET_TEST_CACHE");
    if (!path || !*path) SKIP("Set ELDORIA_ASSET_TEST_CACHE to the native review cache");
    const eld::cache::Cache cache(path);
    const auto archive = eld::archive::ArchiveReader{}.read(cache.open(eld::cache::IndexId::Config), 3);
    const auto& data = archive.get("data").payload;
    const auto table = eld::interface::WidgetDecoder{}.decode(data);
    const eld::interface::WidgetStore widgets(cache);
    const auto ids = widgets.listIds();
    REQUIRE(ids.size() == table.records.size());
    std::size_t identical = 0;
    for (std::size_t index = 0; index < ids.size(); ++index) {
        const auto& record = table.records[index];
        CAPTURE(record.definition.id, record.definition.type);
        CHECK(ids[index] == record.definition.id);
        CHECK(*widgets.read(ids[index]) == record.definition);
        const auto body = eld::interface::WidgetEncoder{}.encode(record.definition);
        identical += std::ranges::equal(body, std::span(data).subspan(record.bodyOffset, record.bodySize));
    }
    std::cout << "Widget records " << ids.size() << ", byte-identical bodies " << identical << '\n';
}


TEST_CASE("Binary layouts reject gaps overlaps and out-of-range sections",
          "[binary-layout]") {
    eld::binary::BinaryLayout layout;

    CHECK(layout.covers(0));
    CHECK_FALSE(layout.covers(1));

    layout.add("First", 0, 2);
    layout.add("Second", 2, 3);

    CHECK(layout.covers(5));
    CHECK_FALSE(layout.covers(4));
    CHECK_FALSE(layout.covers(6));

    layout.clear();
    layout.add("Gap", 1, 2);
    CHECK_FALSE(layout.covers(3));

    layout.clear();
    layout.add("First", 0, 2);
    layout.add("Overlap", 1, 2);
    CHECK_FALSE(layout.covers(3));

    CHECK_THROWS(layout.opcode(1, "Invalid", 5, 2));
}

TEST_CASE("Definition binary inspection retains exact opcode boundaries",
          "[binary-layout]") {
    const std::vector<std::uint8_t> bytes{
        2, 'G', 'a', 't', 'e', 10,
        14, 2,
        24, 0, 42,
        17,
        0
    };

    eld::binary::BinaryLayout layout;
    const auto decoded =
        eld::location::LocationDecoder{}.decode(bytes, &layout);

    CHECK(decoded.name == "Gate");
    CHECK(decoded.width == 2);
    CHECK(decoded.animationId == 42);

    REQUIRE(layout.covers(bytes.size()));
    REQUIRE(layout.sections().size() == 5);

    const std::vector<std::size_t> offsets{0, 6, 8, 11, 12};
    const std::vector<std::size_t> sizes{6, 2, 3, 1, 1};

    for (std::size_t i = 0; i < offsets.size(); ++i) {
        CHECK(layout.sections()[i].offset == offsets[i]);
        CHECK(layout.sections()[i].size == sizes[i]);
    }

    const std::vector<std::uint8_t> empty{0};
    eld::location::LocationDecoder{}.decode(empty, &layout);

    REQUIRE(layout.sections().size() == 1);
    CHECK(layout.covers(1));
}
