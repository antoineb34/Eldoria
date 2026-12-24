#include <catch2/catch_test_macros.hpp>

#include "render/pipeline/RenderQueue.h"

#include <utility>

TEST_CASE("World submissions preserve scene indices and sort blended sections", "[render][queue]")
{
    using namespace eld::render;
    Model source;
    source.materials.resize(2);
    source.materials[0].alphaMode = AlphaMode::Masked;
    source.materials[1].alphaMode = AlphaMode::Blended;
    auto& mesh = source.meshes.emplace_back();
    mesh.vertices = {{{-1, -1, 0}}, {{1, -1, 0}}, {{0, 1, 0}}};
    mesh.indices = {0, 1, 2, 0, 2, 1};
    mesh.sections = {{0, 3, 0}, {3, 3, 1}};
    const auto mixed = Model::create(source);
    mesh.sections.erase(mesh.sections.begin());
    const auto blended = Model::create(std::move(source));

    Scene scene;
    scene.objects.push_back({.model = mixed, .overlay = true});
    scene.objects.push_back({.model = mixed, .transform = {{0, 0, -3}}});
    scene.objects.push_back({.model = blended, .transform = {{0, 0, -9}}});
    scene.objects.push_back({.model = blended, .visible = false});
    scene.objects.push_back({.model = blended, .transform = {{0, 0, -9}}});
    const RenderQueue queue(scene);
    REQUIRE(queue.items.size() == 5);
    CHECK(queue.items[0].index == 1);
    CHECK(queue.items[0].pass == RenderPass::Solid);
    CHECK(queue.items[1].index == 2);
    CHECK(queue.items[2].index == 4);
    CHECK(queue.items[3].index == 1);
    CHECK(queue.items[3].continuation);
    CHECK(queue.items[3].pass == RenderPass::Transparent);
    CHECK(queue.items[4].index == 0);
    CHECK(queue.items[4].pass == RenderPass::Overlay);
    CHECK_FALSE(acceptsMaterial(RenderPass::Solid, AlphaMode::Blended));
    CHECK_FALSE(acceptsMaterial(RenderPass::Transparent, AlphaMode::Masked));
    CHECK(acceptsMaterial(RenderPass::Solid, AlphaMode::Masked));
}
