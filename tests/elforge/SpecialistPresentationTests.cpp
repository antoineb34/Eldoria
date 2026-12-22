#include <catch2/catch_test_macros.hpp>

#include <array>
#include "../support/CacheFixture.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"
#include "explorer/SpecialistPresentation.h"
#include "views/interface/InterfaceView.h"

namespace {
using namespace eld::elforge;
using T = CacheTreeNodeType;

TEST_CASE("Each cache tree type has a primary document presentation", "[specialists][unit][elforge]") {
    constexpr std::array groups{T::Root,T::Index,T::Archive,T::DefinitionGroup};
    constexpr std::array raw{T::File,T::ArchiveFile};
    constexpr std::array definitions{T::Floor,T::IdentityKit,T::Location,T::Npc,T::Item,T::Sequence,
                                     T::SpotAnimation,T::Varp,T::Varbit,T::Parameter,T::Message,T::MessageAnimation};
    constexpr std::array previews{T::Model,T::Animation,T::Texture,T::Sprite,T::SpriteFrame,
                                  T::Image,T::Font,T::Widget,T::Midi,T::MapRegion};
    for (const auto type : groups) CHECK(nativeContent(type) == NativeContent::Browser);
    for (const auto type : raw) CHECK(nativeContent(type) == NativeContent::Bytes);
    for (const auto type : definitions) CHECK(nativeContent(type) == NativeContent::Record);
    for (const auto type : previews) CHECK(nativeContent(type) == NativeContent::Visual);
}

TEST_CASE("A container opens its own children and does not reuse stale cache identities", "[specialists][unit][elforge]") {
    CacheTreeNode root{.type=T::Root,.key="cache"};
    auto& index = root.children.emplace_back(CacheTreeNode{.type=T::Index,.key="index/0",.indexId=0});
    auto& archive = index.children.emplace_back(CacheTreeNode{.type=T::Archive,.key="index/0/archive/2",
                                                              .indexId=0,.archiveId=2});
    auto& group = archive.children.emplace_back(CacheTreeNode{.type=T::DefinitionGroup,
        .key="index/0/archive/2/flo",.indexId=0,.archiveId=2,.fileId=7});
    group.children.push_back({.type=T::Floor,.key="index/0/archive/2/flo/1",.definitionId=1,
                              .indexId=0,.archiveId=2,.fileId=7});
    CHECK(selectedContainer(root,{}) == nullptr);
    CHECK(selectedContainer(root,{.type=T::Root,.key=root.key}) == &root);
    CHECK(selectedContainer(root,{.type=T::Index,.key=index.key,.indexId=0}) == &index);
    CHECK(selectedContainer(root,{.type=T::Archive,.key=archive.key,.indexId=0,.archiveId=2}) == &archive);
    CacheSelection selection{.type=T::DefinitionGroup,.key=group.key,.indexId=0,.archiveId=2,.fileId=7};
    REQUIRE(selectedContainer(root,selection) == &group);
    selection.archiveId = 3;
    CHECK_FALSE(selectedContainer(root,selection));
    selection.archiveId = 2;
    selection.type = T::ArchiveFile;
    CHECK_FALSE(selectedContainer(root,selection));
    selection.type = T::DefinitionGroup;
    archive.children.clear();
    CHECK_FALSE(selectedContainer(root,selection));
}

TEST_CASE("Widget preview sizes use signed padding and decorations follow their native slot", "[specialists][unit][elforge]") {
    eld::interface::WidgetDefinition grid{.type=2,.width=3,.height=5,.inventoryPaddingX=4,.inventoryPaddingY=6};
    const auto [x,y] = InterfaceView::inventoryOffset(grid,{.slot=7,.x=2,.y=-1});
    CHECK(x == 38);
    CHECK(y == 75);
    const auto [width,height] = InterfaceView::viewSize(grid);
    CHECK(width == 104);
    CHECK(height == 184);
    grid.type = 7;
    grid.itemPaddingX = -3;
    grid.itemPaddingY = 4;
    CHECK(InterfaceView::viewSize(grid).first == 90);
    CHECK(InterfaceView::viewSize(grid).second == 176);
    grid.width = 65535;
    grid.itemPaddingX = 32767;
    CHECK(InterfaceView::viewSize(grid).first > 0);
}

TEST_CASE("Widget preview permits repeated children and stops runaway expansion", "[specialists][unit][elforge]") {
    using namespace eld;
    const test::CacheFixture fixture;
    const auto cache = fixture.cache();
    auto config = cache.open(cache::IndexId::Config);
    for (int i=0; i<3; ++i) REQUIRE(config.create({{0},binary::CompressionType::None}) == i);
    const archive::ArchiveWriter source{{{archive::hashName("data"),{0,0}}}};
    REQUIRE(config.create({source.serialize(archive::ArchiveCompression::None),binary::CompressionType::None}) == 3);
    interface::WidgetStore widgets(cache);
    REQUIRE(widgets.create({.type=0}) == 0);
    interface::WidgetDefinition root{.id=1,.type=0,.children={{1,0,0},{99,0,0},{0,2,3},{0,4,5}}};
    auto view = InterfaceView{}.build(root,widgets);
    REQUIRE(view);
    CHECK_FALSE(view->truncated);
    REQUIRE(view->root.children.size() == 2);
    CHECK(view->root.children[0].x == 2);
    CHECK(view->root.children[1].x == 4);
    root.children.resize(5000,{0,2,3});
    view = InterfaceView{}.build(root,widgets);
    REQUIRE(view);
    CHECK(view->truncated);
    CHECK(view->root.children.size() < root.children.size());
}
} // namespace
