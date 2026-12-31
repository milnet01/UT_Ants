#include "BakeFixture.h"

#include "core/FileSystem.h"
#include "core/Process.h"
#include "ubake/Bake.h"
#include "umat/Png.h"
#include "ut-enlarge/Cli.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <filesystem>
#include <initializer_list>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
using namespace uta::test::bake;

struct Run {
    int status;
    std::string out;
    std::string err;
};

TextureSpec texture(std::string name, Picture picture) {
    TextureSpec spec;
    spec.name = std::move(name);
    spec.picture = std::move(picture);
    return spec;
}

struct EnlargeFixture {
    TempDir dir;
    fs::path root = dir.path() / uta::fs::pathFromUtf8("picture space \u00e9");
    fs::path install = root / "install";
    fs::path out = root / "replacements";
    fs::path package = install / "Textures" / "TexPkg.utx";
    fs::path enlarger = root / uta::fs::pathFromUtf8("nearest \u00e9" +
        uta::fs::utf8(uta::fs::pathFromUtf8(UTA_TEST_ENLARGER).extension()));
    fs::path final = out / "texpkg" / "metal.plate.png";

    EnlargeFixture() {
        auto plate = texture("Plate", {4, 4, {0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 1, 1, 0, 0, 1, 0},
                                       {{0, 0, 0, 0}, {255, 0, 0, 255}}});
        plate.group = "Metal";
        plate.masked = true;
        writeFile(package, texturePackage({plate}));
        REQUIRE(fs::copy_file(uta::fs::pathFromUtf8(UTA_TEST_ENLARGER), enlarger));
    }

    Run run(const fs::path& input, std::initializer_list<std::string_view> options = {}) const {
        const std::string installArg = uta::fs::utf8(install), outArg = uta::fs::utf8(out);
        const std::string program = uta::fs::utf8(enlarger), file = uta::fs::utf8(input);
        std::vector<std::string_view> args{"--install", installArg, "--enlarger", program, "--out", outArg};
        args.insert(args.end(), options);
        args.push_back(file);
        std::ostringstream stdoutText, stderrText;
        const int status = uta::tools::texture_enlarge::runCli(args, stdoutText, stderrText);
        return {status, stdoutText.str(), stderrText.str()};
    }
};

} // namespace

TEST_CASE("UTA-0107: grouped replacement has seamless edges and binary alpha", "[enlarge]") {
    const EnlargeFixture fixture;
    const Run run = fixture.run(fixture.package, {"--scale", "3"});
    INFO(run.out << run.err);
    REQUIRE(run.status == 0);
    const auto bytes = uta::fs::readFile(fixture.final);
    REQUIRE(bytes.has_value());
    const auto image = uta::umat::decodePng(*bytes);
    REQUIRE(image.has_value());
    REQUIRE(image->width == 12);
    REQUIRE(image->height == 12);
    CHECK(image->pixels[3] == std::byte{0});
    CHECK(image->pixels[(6 * 12 + 6) * 4 + 3] == std::byte{255});
    CHECK(image->pixels[0] == std::byte{255});
    for (std::size_t y = 0; y < 12; ++y)
        for (std::size_t c = 0; c < 4; ++c) {
            CAPTURE(y, c);
            CHECK(image->pixels[(y * 12) * 4 + c] == image->pixels[(y * 12 + 11) * 4 + c]);
        }
}

TEST_CASE("UTA-0107: a map's imported, embedded, mover and prop replacements reach the bake", "[enlarge]") {
    const EnlargeFixture fixture;
    auto content = standardFixture();
    const auto skin = content.map.addTexture(texture("Skin", picture(5)));
    const auto mesh = content.map.addLodMesh("Cube", cubeMesh(skin));
    const auto decoration = content.map.importClass("Engine", "Decoration");
    const auto prop = content.map.addClass("Prop", decoration,
                                           {byteProperty("DrawType", 2), objectProperty("Mesh", mesh)});
    content.map.addActor("Cube0", prop, {});
    const auto map = writeInstall(fixture.install, content);
    Packer engine;
    const auto brush = engine.addClass("Brush", 0, {boolProperty("bStatic", true)});
    engine.addClass("Mover", brush, {boolProperty("bStatic", false)});
    engine.addExport(0, 0, "Actor", {});
    engine.addClass("Decoration");
    writeFile(fixture.install / "System" / "Engine.u", engine.build());
    const Run run = fixture.run(map, {"--model", "red"});
    INFO(run.out << run.err);
    REQUIRE(run.status == 0);
    CHECK(fs::is_regular_file(fixture.final));
    CHECK(fs::is_regular_file(fixture.out / "texpkg" / "metal.door.png"));
    CHECK(fs::is_regular_file(fixture.out / "dm-fixture" / "base.wall.png"));
    CHECK(fs::is_regular_file(fixture.out / "dm-fixture" / "skin.png"));
    uta::ubake::BakeRequest request;
    request.install = fixture.install;
    request.map = map;
    request.outDir = fixture.root / "bakes";
    request.replacements = fixture.out;
    uta::JobSystem jobs(2);
    const auto baked = uta::ubake::bakeToDirectory(request, jobs);
    if (!baked) FAIL(baked.error().message());
    REQUIRE(baked->result.has_value());
    CHECK(baked->result->skippedReplacements.empty());
    bool replaced = false;
    for (const auto& light : baked->result->materialLight)
        if (light.id == "texpkg.metal.plate")
            replaced = light.albedo.r > 0.99 && light.albedo.g < 0.01 && light.albedo.b < 0.01;
    CHECK(replaced);
}

TEST_CASE("UTA-0107: failed enlarger outputs are counted and the work folder is removed", "[enlarge]") {
    const EnlargeFixture fixture;
    for (const std::string_view mode : {"missing", "wrong-size", "non-png", "exit-error"}) {
        const Run run = fixture.run(fixture.package, {"--model", mode});
        CAPTURE(mode, run.out, run.err);
        CHECK(run.status == 1);
        CHECK(run.out.find("1 failed") != std::string::npos);
        CHECK(run.err.find("metal.plate.png") != std::string::npos);
        CHECK_FALSE(fs::exists(fixture.final));
        REQUIRE(fs::is_directory(fixture.out));
        CHECK(fs::is_empty(fixture.out));
    }
}

TEST_CASE("UTA-0107: dry-run creates nothing and force replaces an existing file", "[enlarge]") {
    const EnlargeFixture fixture;
    const Run dry = fixture.run(fixture.package, {"--dry-run", "--model", "exit-error"});
    INFO(dry.out << dry.err);
    CHECK(dry.status == 0);
    CHECK(dry.out.find("metal.plate.png") != std::string::npos);
    CHECK_FALSE(fs::exists(fixture.out));

    const auto existing = fixture.out / "TexPkg" / "Metal.Plate.PNG";
    writeFile(existing, {1, 2, 3});
    const Run skip = fixture.run(fixture.package, {"--model", "exit-error"});
    INFO(skip.out << skip.err);
    CHECK(skip.status == 0);
    const auto before = uta::fs::readFile(existing);
    REQUIRE(before.has_value());
    CHECK(*before == asByteVector({1, 2, 3}));
    const Run force = fixture.run(fixture.package, {"--force"});
    INFO(force.out << force.err);
    REQUIRE(force.status == 0);
    const auto after = uta::fs::readFile(existing);
    REQUIRE(after.has_value());
    CHECK(uta::umat::decodePng(*after).has_value());
}

TEST_CASE("UTA-0107: process runner preserves one quoted UTF-8 argument and child exit status", "[core][enlarge]") {
    const EnlargeFixture fixture;
    const std::array<std::string_view, 2> args{"--echo", "space \u00e9 \"quote\" \\"};
    const auto status = uta::runProcess(fixture.enlarger, args);
    if (!status) FAIL(status.error().message());
    CHECK(*status == 42);
    const auto missing = uta::runProcess(fixture.root / "missing executable", args);
    CHECK_FALSE(missing.has_value());
}

TEST_CASE("UTA-0107: procedural, animated and oversized textures are counted", "[enlarge]") {
    const EnlargeFixture fixture;
    MapBuilder map;
    auto frame = texture("Frame", picture(1));
    const auto last = map.addTexture(frame);
    frame.name = "First";
    frame.animNext = last;
    const auto first = map.addTexture(frame);
    auto fire = texture("Fire", picture(1));
    fire.className = "FireTexture";
    const auto procedural = map.addTexture(fire);
    auto large = texture("Large", picture(1));
    large.picture.width = 2048;
    large.picture.indices.resize(2048 * large.picture.height);
    const auto oversized = map.addTexture(large);
    const auto water = map.addTexture(texture("Water01", picture(1)));
    map.addSurface(first).addSurface(last).addSurface(procedural).addSurface(oversized).addSurface(water);
    const auto input = fixture.install / "Maps" / "Skip.unr";
    writeFile(input, map.build());
    const Run run = fixture.run(input, {"--model", "exit-error"});
    INFO(run.out << run.err);
    CHECK(run.status == 0);
    CHECK(run.out.find("2 skipped (procedural)") != std::string::npos);
    CHECK(run.out.find("2 skipped (animated)") != std::string::npos);
    CHECK(run.out.find("1 skipped (over 1024)") != std::string::npos);
    CHECK_FALSE(fs::exists(fixture.out));
}

TEST_CASE("UTA-0107: a full batch has at most 64 pictures", "[enlarge]") {
    const EnlargeFixture fixture;
    std::vector<TextureSpec> many;
    for (unsigned i = 0; i < 65; ++i)
        many.push_back(texture("Texture" + std::to_string(i), picture(1)));
    writeFile(fixture.package, texturePackage(many));
    const Run run = fixture.run(fixture.package, {"--scale", "2"});
    INFO(run.out << run.err);
    CHECK(run.status == 0);
    CHECK(run.out.find("batch of 64 picture(s)") != std::string::npos);
    CHECK(run.out.find("batch of 1 picture(s)") != std::string::npos);
    CHECK(run.out.find("65 written") != std::string::npos);
}

TEST_CASE("UTA-0107: default output is the baker's replacement folder", "[enlarge]") {
    const EnlargeFixture fixture;
#ifdef _WIN32
    const EnvScope data("APPDATA", uta::fs::utf8(fixture.dir.path()));
#else
    const EnvScope data("XDG_DATA_HOME", uta::fs::utf8(fixture.dir.path()));
#endif
    const std::string install = uta::fs::utf8(fixture.install), program = uta::fs::utf8(fixture.enlarger);
    const std::string package = uta::fs::utf8(fixture.package);
    const std::array<std::string_view, 5> args{"--install", install, "--enlarger", program, package};
    std::ostringstream out, err;
    const int status = uta::tools::texture_enlarge::runCli(args, out, err);
    INFO(out.str() << err.str());
    REQUIRE(status == 0);
    const auto directory = uta::fs::dataDirectory();
    REQUIRE(directory.has_value());
    CHECK(fixture.run(fixture.package, {"--scale", "5"}).status == 2);
    const auto bytes = uta::fs::readFile(*directory / "replacements" / "texpkg" / "metal.plate.png");
    REQUIRE(bytes.has_value());
    const auto picture = uta::umat::decodePng(*bytes);
    REQUIRE(picture.has_value());
    CHECK(picture->width == 16);
    CHECK(picture->height == 16);
}
