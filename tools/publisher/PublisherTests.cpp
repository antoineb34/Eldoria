#include <catch2/catch_test_macros.hpp>

#include "Publisher.h"
#include "archive/ArchiveHashes.h"
#include "archive/ArchiveWriter.h"

namespace {
using namespace eld::publisher;

struct Fixture {
    fs::path root;

    Fixture() {
        auto pattern = (fs::temp_directory_path() / "eldoria-publisher-XXXXXX").string();
        REQUIRE(::mkdtemp(pattern.data()));
        root = pattern;
    }
    ~Fixture() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }

    Json request() const {
        const auto source = root / "source";
        fs::create_directory(source);
        for (const auto suffix : {"dat", "idx0", "idx1", "idx2", "idx3", "idx4"}) {
            REQUIRE(std::ofstream(source / (std::string("main_file_cache.") + suffix), std::ios::binary));
        }
        const eld::cache::Cache cache(source);
        auto config = cache.open(eld::cache::IndexId::Config);
        constexpr auto raw = eld::binary::CompressionType::None;
        REQUIRE(config.create({{0}, raw}) == 0);
        REQUIRE(config.create({{0}, raw}) == 1);
        eld::archive::ArchiveWriter writer;
        writer.add({eld::archive::hashName("npc.dat"), {0, 1, 0}});
        writer.add({eld::archive::hashName("npc.idx"), {0, 1, 0, 1}});
        REQUIRE(config.create({writer.serialize(), raw}) == 2);
        REQUIRE(std::ofstream(source / ".asset-pipeline-copy"));
        const auto recipe = parseDocument(R"({
            "format":"eldoria.forge.publication","version":2,"steps":[
              {"name":"npc","commit":1,"recipe":{
                "format":"eldoria.forge","version":1,"target":{"type":"definition","family":"npc","id":0},
                "commands":[{"type":"definition.set","fields":{"name":"Guard"}}]
              }}
            ]
        })");
        const auto prepared = eld::forge::PublicationPlan::readSelfContained(recipe.dump()).inspect(cache, {});
        fs::remove(source / ".asset-pipeline-copy");
        for (const auto& entry : fs::directory_iterator(source))
            fs::permissions(entry.path(), fs::perms::owner_read);
        return {{"format","eldoria.forge.release"}, {"version",1u}, {"commit_revision",1u},
                {"source_snapshot",prepared.sourceSnapshot}, {"candidate_snapshot",prepared.publishedSnapshot},
                {"plan",recipe}};
    }
};

TEST_CASE("A publisher denies author accounts, ambiguous requests and alternate destinations", "[publisher]") {
    auto config = Json{{"author_uid",::getuid()}, {"publisher_uid",::getuid()},
        {"source","/source"}, {"project","/project"}, {"release_root","/releases"}};
    REQUIRE_THROWS(settings(config));
    config["publisher_uid"] = ::getuid() + 1;
    REQUIRE_THROWS(settings(config));
    REQUIRE_THROWS(account(0u));
    REQUIRE_THROWS(account(-1));
    REQUIRE_THROWS(account(1.0));
    REQUIRE_THROWS(parseDocument(R"({"version":1,"version":2})"));
    const Fixture fixture;
    for (auto name : {"", "..", ".cache", "/tmp/out", "a/b", "a b", "a\n"}) {
        REQUIRE_THROWS(destination(fixture.root, name));
    }
    REQUIRE(destination(fixture.root, "Village-1.0") == fixture.root / "Village-1.0");
}

TEST_CASE("The publisher rejects a missing, withdrawn, replaced or stale reviewed file", "[publisher]") {
    const Fixture fixture;
    const auto path = fixture.root / "request";
    REQUIRE_THROWS(LockedFile(path, ::getuid(), 8));
    REQUIRE(std::ofstream(path) << "prepared");
    fs::permissions(path, fs::perms::owner_read | fs::perms::owner_write);
    REQUIRE_THROWS(LockedFile(path, ::getuid(), 7));
    REQUIRE_THROWS(LockedFile(path, ::getuid() + 1, 8));
    fs::create_symlink(path, fixture.root / "link");
    REQUIRE_THROWS(LockedFile(fixture.root / "link", ::getuid(), 8));
    const LockedFile first(path, ::getuid(), 8);
    Descriptor writer(::open(path.c_str(), O_RDWR));
    REQUIRE(writer.get() >= 0);
    REQUIRE(::flock(writer.get(), LOCK_EX | LOCK_NB) != 0);
    first.unlock();
    REQUIRE(::flock(writer.get(), LOCK_EX | LOCK_NB) == 0);
    REQUIRE_THROWS(LockedFile(path, ::getuid(), 8));
    REQUIRE(::flock(writer.get(), LOCK_UN) == 0);
    REQUIRE_NOTHROW(LockedFile(path, ::getuid(), 8).checkSame(first));
    REQUIRE(std::ofstream(path) << "changed");
    REQUIRE_THROWS(LockedFile(path, ::getuid(), 8).checkSame(first));
    REQUIRE(::ftruncate(writer.get(), 0) == 0);
    REQUIRE_THROWS(LockedFile(path, ::getuid(), 8));
    fs::remove(path);
    REQUIRE(std::ofstream(path) << "prepared");
    REQUIRE_THROWS(LockedFile(path, ::getuid(), 8).checkSame(first));
}

TEST_CASE("Only the reviewed native candidate can reach a new release directory", "[publisher]") {
    const Fixture fixture;
    const auto source = fixture.root / "source";
    const auto target = destination(fixture.root, "v1");
    auto manifest = fixture.request();
    const auto path = fixture.root / "request";
    REQUIRE(std::ofstream(path) << manifest.dump());
    fs::permissions(path, fs::perms::owner_read);
    const LockedFile current(path, ::getuid(), 8192);
    Candidate candidate(fixture.root);

    SECTION("a standalone recipe plan cannot be used as project history") {
        manifest["plan"]["version"] = 1u;
        manifest["plan"]["steps"][0].erase("commit");
        REQUIRE_THROWS(candidate.build(source, manifest, target));
        REQUIRE_FALSE(fs::exists(target));
    }
    SECTION("invalid version") {
        manifest["version"] = 2u;
        REQUIRE_THROWS(candidate.build(source, manifest, target));
        REQUIRE_FALSE(fs::exists(target));
    }
    SECTION("author tries to supply a destination") {
        manifest["destination"] = target.string();
        REQUIRE_THROWS(candidate.build(source, manifest, target));
        REQUIRE_FALSE(fs::exists(target));
    }
    SECTION("candidate mismatch") {
        manifest["candidate_snapshot"] = "stale";
        REQUIRE_THROWS(candidate.build(source, manifest, target));
        REQUIRE_FALSE(fs::exists(target));
    }
    SECTION("same-name replacement invalidates the review even with the previous file locked") {
        const auto review = candidate.build(source, manifest, target);
        fs::remove(path);
        REQUIRE(std::ofstream(path) << manifest.dump());
        REQUIRE_THROWS(candidate.promote(source, review, current));
        REQUIRE_FALSE(fs::exists(target));
    }
    SECTION("source changes during review") {
        const auto review = candidate.build(source, manifest, target);
        const auto file = source / "main_file_cache.idx4";
        fs::permissions(file, fs::perms::owner_write, fs::perm_options::add);
        REQUIRE(std::ofstream(file, std::ios::app) << "changed");
        REQUIRE_THROWS(candidate.promote(source, review, current));
        REQUIRE_FALSE(fs::exists(target));
    }
    SECTION("destination appears during review") {
        const auto review = candidate.build(source, manifest, target);
        fs::create_directory(target);
        REQUIRE_THROWS(candidate.promote(source, review, current));
        REQUIRE(fs::is_empty(target));
    }
    SECTION("successful promotion preserves source and review identity") {
        const auto review = candidate.build(source, manifest, target);
        REQUIRE_FALSE(fs::exists(target));
        REQUIRE(review.at("commit_revision") == manifest.at("commit_revision"));
        REQUIRE(review.at("destination").get<std::string>() == target.string());
        REQUIRE(review.at("candidate_snapshot") == manifest.at("candidate_snapshot"));
        REQUIRE(review.at("source_snapshot") == manifest.at("source_snapshot"));
        REQUIRE(review.at("assets").at(0).at("name") == "npc");
        candidate.promote(source, review, current);
        REQUIRE(eld::forge::cacheFingerprint(source) == manifest.at("source_snapshot").get<std::string>());
        REQUIRE(eld::forge::cacheFingerprint(target) == manifest.at("candidate_snapshot").get<std::string>());
        REQUIRE(fs::exists(target / ".eldoria-immutable-base"));
        REQUIRE_FALSE(fs::exists(target / ".asset-pipeline-copy"));
    }
}
}
