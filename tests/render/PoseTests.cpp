#include <array>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <numbers>
#include <span>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "render/scene/Raycast.h"
#include "FixtureEnvironment.h"
#include "render/backend/opengl/OpenGLRenderer.h"
#include "render/backend/software/SoftwareRenderer.h"
#include "render/model/Pose.h"
#include "platform/Window.h"
#include "render/backend/opengl/Context.h"

namespace {

using namespace eld::render;
using eld::math::Mat4;
using eld::math::Vec3;
using opengl::OpenGLRenderer;
constexpr int Size = 128;

eld::render::Mesh quad(const std::array<Vec3, 4>& points, Vec3 normal) {
    return {.vertices = {{points[0], normal, {0, 0}}, {points[1], normal, {1, 0}},
                         {points[2], normal, {0, 1}}, {points[3], normal, {1, 1}}},
            .indices = {0, 1, 2, 2, 1, 3}, .sections = {{0, 6, 0}}};
}

std::shared_ptr<const eld::render::Model> panel(std::uint32_t jointCount = 2) {
    auto mesh = quad({Vec3{63.5f,-0.5f,-3}, {64.5f,-0.5f,-3}, {63.5f,0.5f,-3}, {64.5f,0.5f,-3}}, {0, 0, 1});
    mesh.jointCount = jointCount;
    mesh.influences.resize(4, {{0, 1}, {0.5f, 0.5f}});
    const auto texture = Texture::create(2, 1, {255, 128, 0, 0, 255, 64, 0, 191});
    return eld::render::Model::create({{std::move(mesh)}, {{.texture = texture, .alphaMode = AlphaMode::Blended, .doubleSided = true}}});
}

MeshPose moved(float y, std::size_t jointCount = 2) {
    MeshPose pose;
    pose.rigid = Mat4::translation({-64, y, 0});
    pose.palette.resize(jointCount, pose.rigid);
    pose.palette[0] = Mat4::translation({-64, y - 0.25f, 0});
    pose.palette[1] = Mat4::translation({-64, y + 0.25f, 0});
    return pose;
}

eld::render::Scene sceneFor() {
    eld::render::Scene scene;
    scene.camera.viewportWidth = Size;
    scene.camera.viewportHeight = Size;
    scene.camera.farPlane = 128;
    return scene;
}

eld::render::Scene cpuReference(eld::render::Scene scene) {
    for (auto& object : scene.objects) {
        if (object.pose) {
            object.model = deformModel(object.model, *object.pose);
            object.pose.reset();
        }
    }
    return scene;
}

std::vector<std::uint8_t> readFramebuffer() {
    std::vector<std::uint8_t> pixels(Size * Size * 4);
    glReadPixels(0, 0, Size, Size, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    REQUIRE(glGetError() == GL_NO_ERROR);
    return pixels;
}

}

TEST_CASE("Poses validate their binding and deform software and transparent raycasts consistently", "[pose]") {
    const auto model = panel();
    const auto a = Pose::create(model, {moved(0)});
    const auto b = Pose::create(model, {moved(1)});
    CHECK_THROWS(Pose::create(model, {}));
    CHECK_THROWS(Pose::create(model, {moved(0, 3)}));
    CHECK_THROWS(a->requireModel(panel()));
    auto malformed = *model;
    malformed.meshes[0].influences[0].weights[1] = 0.6f;
    CHECK_THROWS(eld::render::Model::create(malformed));
    malformed = *model;
    malformed.meshes[0].influences[0].joints[0] = 2;
    CHECK_THROWS(eld::render::Model::create(malformed));
    const auto vertices = deformVertices(model->meshes[0], a->meshes()[0]);
    CHECK(vertices[0].position.x == -0.5f);
    CHECK(vertices[0].position.y == -0.5f);
    CHECK(model->meshes[0].vertices[0].position.x == 63.5f);
    REQUIRE(a->bounds());
    CHECK(a->bounds()->minimum.x <= -0.5f);

    auto scene = sceneFor();
    scene.objects = {{.model = model, .pose = a}, {.model = model, .pose = b}};
    const auto hit = eld::render::raycast(scene, 72, 64);
    REQUIRE(hit);
    CHECK(hit->objectIndex == 0);
    CHECK(hit->depth == Catch::Approx(3));
    CHECK_FALSE(eld::render::raycast(scene, 56, 64));
    scene.objects[0].pose.reset();
    CHECK_FALSE(eld::render::raycast(scene, 72, 64));
    scene.objects[0].pose = a;
    for (auto& object : scene.objects) object.transform.position.z = 6;
    const SoftwareRenderer software;
    const auto actual = software.render(scene, {0, 0, 0, 0});
    const auto expected = software.render(cpuReference(scene), {0, 0, 0, 0});
    std::size_t coloured = 0;
    for (unsigned y = 0; y < Size; ++y) {
        for (unsigned x = 0; x < Size; ++x) {
            const auto [r, g, b, alpha] = actual.color().at(x, y);
            const auto [er, eg, eb, ea] = expected.color().at(x, y);
            REQUIRE(std::array{r, g, b, alpha} == std::array{er, eg, eb, ea});
            coloured += r != 0;
        }
    }
    CHECK(coloured > 50);
}

TEST_CASE("OpenGL poses match CPU reference pixels and reuse shared geometry", "[pose][opengl]") {
    eld::platform::Window window("OpenGL skinning", Size, Size,
        eld::platform::GraphicsApi::OpenGL, eld::platform::Window::Mode::Offscreen);
    const eld::render::opengl::Context context(window);
    REQUIRE(context.native() != nullptr);
    const auto model = panel();
    auto scene = sceneFor();
    const OpenGLRenderer::FrameOptions shader{.skinning = OpenGLRenderer::SkinningMode::Shader};
    for (const auto style : {OpenGLRenderer::Style::LitWorld, OpenGLRenderer::Style::UnlitPreview}) {
        scene.objects = {{.model = model, .pose = Pose::create(model, {moved(0)})},
                         {.model = model, .pose = Pose::create(model, {moved(1)})}};
        if (style == OpenGLRenderer::Style::UnlitPreview) {
            for (auto& object : scene.objects) object.transform.position.z = 6;
        }
        OpenGLRenderer renderer(style);
        auto first = renderer.render(scene, shader);
        CHECK(first.uniqueModels == 1);
        CHECK(first.modelUploads == 1);
        CHECK(first.geometryUploadBytes > 0);
        CHECK(first.poseUploadBytes == 2 * 3 * sizeof(Mat4));
        CHECK(first.drawCalls == 2);
        auto pixels = readFramebuffer();
        REQUIRE(pixels[(Size * (Size / 2) + Size / 2 + 8) * 4] > 0);
        renderer.render(cpuReference(scene), {});
        CHECK(std::ranges::equal(readFramebuffer(), pixels));
        scene.objects[0].pose = Pose::create(model, {moved(-0.5f)});
        const auto second = renderer.render(scene, shader);
        CHECK(second.modelUploads == 0);
        CHECK(second.geometryUploadBytes == 0);
        CHECK_FALSE(std::ranges::equal(readFramebuffer(), pixels));
        renderer.render(cpuReference(scene), {});
        const auto next = readFramebuffer();
        renderer.render(scene, shader);
        CHECK(std::ranges::equal(readFramebuffer(), next));
    }

    auto oversized = panel(257);
    scene.objects = {{.model = oversized, .pose = Pose::create(oversized, {moved(0, 257)})}};
    auto renderer = OpenGLRenderer(OpenGLRenderer::Style::LitWorld);
    const auto stats = renderer.render(scene, shader);
    CHECK(stats.poseFallbacks == 1);
    CHECK(stats.poseUploadBytes == 0);
    const auto pixels = readFramebuffer();
    renderer.render(cpuReference(scene), {});
    CHECK(std::ranges::equal(readFramebuffer(), pixels));

    scene.objects = {{.model = model, .pose = Pose::create(model, {moved(0)})}};
    renderer.render(scene, shader);
    const auto shaderPixels = readFramebuffer();
    CHECK(renderer.render(scene, {.skinning = OpenGLRenderer::SkinningMode::Cpu}).poseFallbacks == 1);
    CHECK(std::ranges::equal(readFramebuffer(), shaderPixels));

    auto shear = Mat4::scale({1, 1.5f, 1});
    shear.m[0][2] = 0.5f;
    const auto origin = Mat4::translation({-64, 0, 0});
    scene.objects[0].pose = Pose::create(model, {{origin, {
        origin * shear,
        origin * Mat4::scale({0.5f, 1, 1}) * shear
    }}});
    const auto deformed = deformVertices(model->meshes[0], scene.objects[0].pose->meshes()[0]);
    CHECK(deformed[0].normal.x == Catch::Approx(-1 / std::sqrt(5.0f)));
    CHECK(deformed[0].normal.z == Catch::Approx(2 / std::sqrt(5.0f)));
    scene.environment = eld::test::FixtureEnvironment;
    scene.environment->shadows = false;
    const OpenGLRenderer::FrameOptions lit{.skinning = OpenGLRenderer::SkinningMode::Shader};
    renderer.render(scene, lit);
    const auto shaded = readFramebuffer();
    renderer.render(cpuReference(scene), lit);
    CHECK(std::ranges::equal(readFramebuffer(), shaded));
}

TEST_CASE("OpenGL deforms offscreen shadow casters at the same positions as the CPU reference", "[pose][opengl]") {
    eld::platform::Window window("Posed shadow", Size, Size,
        eld::platform::GraphicsApi::OpenGL, eld::platform::Window::Mode::Offscreen);
    const eld::render::opengl::Context context(window);
    REQUIRE(context.native() != nullptr);
    auto scene = sceneFor();
    scene.camera.position = {0, 12, 0};
    scene.camera.rotation.x = -std::numbers::pi_v<float> / 2;
    scene.camera.verticalFov = 0.35f;
    const auto receiver = eld::render::Model::create({{quad({Vec3{-6,0,-6}, {6,0,-6}, {-6,0,6}, {6,0,6}}, {0,1,0})},
                                               {{.doubleSided = true, .unlit = true}}});
    auto wall = quad({Vec3{60.5f,4,1}, {60.5f,4,3}, {60.5f,6.5f,1}, {60.5f,6.5f,3}}, {1,0,0});
    wall.jointCount = 2;
    wall.influences.resize(4, {{0, 1}, {0.25f, 0.75f}});
    const auto caster = eld::render::Model::create({{std::move(wall)}, {{.doubleSided = true}}});
    scene.objects = {{.model = receiver}, {.model = caster, .pose = Pose::create(caster, {moved(0)})}};
    OpenGLRenderer renderer(OpenGLRenderer::Style::LitWorld);
    scene.environment = eld::test::FixtureEnvironment;
    const OpenGLRenderer::FrameOptions options{.skinning = OpenGLRenderer::SkinningMode::Shader};
    const auto stats = renderer.render(scene, options);
    const auto pixels = readFramebuffer();
    CHECK(stats.shadowDrawCalls == 1);
    CHECK(stats.drawCalls == 1);
    const auto cpu = renderer.render(cpuReference(scene), options);
    CHECK(cpu.shadowTriangles == stats.shadowTriangles);
    CHECK(std::ranges::equal(readFramebuffer(), pixels));
    scene.objects.back().pose.reset();
    CHECK(renderer.render(scene, options).shadowDrawCalls == 0);
    CHECK_FALSE(std::ranges::equal(readFramebuffer(), pixels));
}

TEST_CASE("Measure weighted OpenGL and CPU reference deformation", "[.benchmark][pose]") {
    eld::platform::Window window("Pose benchmark", Size, Size,
        eld::platform::GraphicsApi::OpenGL, eld::platform::Window::Mode::Offscreen);
    const eld::render::opengl::Context context(window);
    REQUIRE(context.native() != nullptr);
    OpenGLRenderer renderer(OpenGLRenderer::Style::LitWorld);
    eld::render::Model source;
    source.materials.emplace_back().doubleSided = true;
    auto& mesh = source.meshes.emplace_back();
    mesh.jointCount = 24;
    constexpr unsigned Cells = 56;
    for (unsigned y = 0; y <= Cells; ++y) {
        for (unsigned x = 0; x <= Cells; ++x) {
            mesh.vertices.push_back({{x/56.0f - 0.5f, y/56.0f - 0.5f, -3}, {0, 0, 1}});
            mesh.influences.push_back({{static_cast<std::uint16_t>(y % 24), static_cast<std::uint16_t>((y+1) % 24)}, {0.6f, 0.4f}});
        }
    }
    for (unsigned y = 0; y < Cells; ++y) {
        for (unsigned x = 0; x < Cells; ++x) {
            const auto a = y*(Cells+1) + x;
            mesh.indices.insert(mesh.indices.end(), {a, a+1, a+Cells+1, a+1, a+Cells+2, a+Cells+1});
        }
    }
    mesh.sections = {{0, static_cast<std::uint32_t>(mesh.indices.size()), 0}};
    const auto model = eld::render::Model::create(std::move(source));
    constexpr int Instances = 12, Frames = 16;
    auto scene = sceneFor();
    scene.objects.resize(Instances);
    for (int i = 0; i < Instances; ++i) {
        scene.objects[i].model = model;
        scene.objects[i].transform.position = {(i % 4 - 1.5f)*0.9f, (i / 4 - 1.0f)*0.9f, 0};
    }
    GLint queryBits = 0;
    glGetQueryiv(GL_TIME_ELAPSED, GL_QUERY_COUNTER_BITS, &queryBits);
    GLuint timer = 0;
    if (queryBits > 0) glGenQueries(1, &timer);
    const auto trial = [&](bool cpu) {
        double poseMs = 0, constructionMs = 0, frameMs = 0, drawMs = 0, glMs = 0;
        std::size_t poseBytes = 0, geometryBytes = 0, modelUploads = 0;
        for (int tick = -1; tick < Frames; ++tick) {
            using Clock = std::chrono::steady_clock;
            const auto start = Clock::now();
            for (int i = 0; i < Instances; ++i) {
                MeshPose pose;
                for (int joint = 0; joint < 24; ++joint) {
                    pose.palette.push_back(Mat4::translation({0.04f*std::sin((tick + i + joint)*0.13f), 0, 0}));
                }
                scene.objects[i].pose = Pose::create(model, {std::move(pose)});
            }
            const auto afterPose = Clock::now();
            const auto reference = cpu ? std::optional{cpuReference(scene)} : std::nullopt;
            const auto afterConstruction = Clock::now();
            if (timer) glBeginQuery(GL_TIME_ELAPSED, timer);
            const auto stats = renderer.render(reference ? *reference : scene,
                {.skinning = OpenGLRenderer::SkinningMode::Shader});
            if (timer) glEndQuery(GL_TIME_ELAPSED);
            glFinish();
            const auto finish = Clock::now();
            if (timer && tick >= 0) {
                GLuint64 nanoseconds = 0;
                glGetQueryObjectui64v(timer, GL_QUERY_RESULT, &nanoseconds);
                glMs += static_cast<double>(nanoseconds) / 1e6;
            }
            if (tick >= 0) {
                using Ms = std::chrono::duration<double, std::milli>;
                poseMs += Ms(afterPose - start).count();
                constructionMs += Ms(afterConstruction - afterPose).count();
                drawMs += Ms(finish - afterConstruction).count();
                frameMs += Ms(finish - start).count();
                poseBytes += stats.poseUploadBytes;
                geometryBytes += stats.geometryUploadBytes;
                modelUploads += stats.modelUploads;
            }
        }
        std::cout << (cpu ? "CPU reference" : "OpenGL pose") << " (" << Instances << " instances, " << Frames
                  << " frames): pose " << poseMs/Frames << " ms, construction " << constructionMs/Frames
                  << " ms, synchronized draw " << drawMs/Frames << " ms, frame " << frameMs/Frames
                  << " ms; " << modelUploads << " model uploads, " << geometryBytes << " geometry bytes, "
                  << poseBytes << " palette/rigid bytes";
        if (timer) std::cout << ", GL timer " << glMs/Frames << " ms";
        std::cout << '\n';
        if (!cpu) {
            CHECK(modelUploads == 0);
            CHECK(geometryBytes == 0);
            CHECK(poseBytes > 0);
        }
    };
    std::cout << glGetString(GL_RENDERER) << '\n';
    trial(false);
    trial(true);
    if (timer) glDeleteQueries(1, &timer);
}
