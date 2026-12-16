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
        const auto native = decoder.decode(index.record(ids[id], data));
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
