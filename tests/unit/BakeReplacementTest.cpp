// The player's replacement pictures in a bake --
// docs/specs/UTA-0181-replacement-folder.md INV-2 to INV-7.
//
// Each case bakes BakeFixture's standard map through bakeToDirectory, the
// route ut-bake takes. What a material drew is read from the bake's
// materialLight (UTA-0292): each material's mean colour, taken from the
// picture the material was made from. A solid-colour replacement therefore
// shows as exactly its colour, and the original's four-colour picture as
// something else.

#include "BakeFixture.h"

#include "core/FileSystem.h"
#include "core/Jobs.h"
#include "ubake/Bake.h"
#include "umat/Enlarge.h"
#include "ut-ants/Png.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace uta::test::bake;
using uta::JobSystem;
using uta::ubake::BakeRequest;
using uta::ubake::BakeResult;
using uta::ubake::Verdict;

namespace {

/// A solid `width` x `height` PNG of one RGBA colour.
std::vector<std::byte> solidPng(std::uint32_t width, std::uint32_t height, std::array<std::uint8_t, 4> rgba) {
    std::vector<std::byte> pixels;
    for (std::uint32_t i = 0; i < width * height; ++i)
        for (const std::uint8_t c : rgba) pixels.push_back(static_cast<std::byte>(c));
    auto png = uta::client::encodePng(pixels, width, height);
    REQUIRE(png.has_value());
    return std::move(*png);
}

void put(const fs::path& file, const std::vector<std::byte>& bytes) {
    fs::create_directories(file.parent_path());
    REQUIRE(uta::fs::writeFileAtomically(file, bytes).has_value());
}

/// One fresh bake of the standard map, with `replacements` as the folder and
/// `recipe` as the recipe text, if any.
BakeResult baked(const fs::path& root, const fs::path& replacements, const std::string& recipe = {}) {
    static int run = 0;
    const fs::path dir = root / ("run" + std::to_string(run++));
    const fs::path install = dir / "install";
    const fs::path map = writeInstall(install, standardFixture());
    BakeRequest request;
    request.install = install;
    request.map = map;
    request.outDir = dir / "out";
    request.replacements = replacements;
    if (!recipe.empty()) {
        const fs::path file = dir / "fixture.recipe";
        put(file, std::vector<std::byte>(reinterpret_cast<const std::byte*>(recipe.data()),
                                         reinterpret_cast<const std::byte*>(recipe.data() + recipe.size())));
        request.recipes.named = file;
    }
    JobSystem jobs(2);
    auto outcome = uta::ubake::bakeToDirectory(request, jobs);
    if (!outcome.has_value()) FAIL("bake refused: " << outcome.error().message());
    REQUIRE(outcome->verdict == Verdict::Written);
    REQUIRE(outcome->result.has_value());
    return std::move(*outcome->result);
}

std::optional<uta::ubake::Rgb> albedoOf(const BakeResult& result, std::string_view id) {
    for (const auto& light : result.materialLight)
        if (light.id == id) return light.albedo;
    return std::nullopt;
}

const uta::ubundle::CompressedTexture* baseOf(const BakeResult& result, std::string_view id) {
    REQUIRE(result.bundle.textures.has_value());
    for (const auto& texture : *result.bundle.textures)
        if (texture.name == std::string(id) + ":base") return &texture;
    return nullptr;
}

bool isRed(const uta::ubake::Rgb& c) { return c.r > 0.99 && c.g < 0.01 && c.b < 0.01; }

constexpr std::string_view FLOOR = "dm-fixture.floor";

} // namespace

TEST_CASE("UTA-0181: a replacement draws its own picture", "[ubake][replacement]") {
    // INV-2.
    const TempDir dir;
    const fs::path folder = dir.path() / "replacements";
    const auto original = albedoOf(baked(dir.path(), {}), FLOOR);
    REQUIRE(original.has_value());
    REQUIRE_FALSE(isRed(*original));

    put(folder / "DM-Fixture" / "Floor.PNG", solidPng(8, 8, {255, 0, 0, 255}));
    const BakeResult replaced = baked(dir.path(), folder);
    REQUIRE(albedoOf(replaced, FLOOR).has_value());
    CHECK(isRed(*albedoOf(replaced, FLOOR)));
    CHECK(replaced.skippedReplacements.empty());

    // The recipe turns it off, and the original is drawn again.
    const BakeResult off = baked(dir.path(), folder,
                                 "ut-ants recipe 10\n[map]\nfile = dm-fixture\n\n[material dm-fixture.floor]\n"
                                 "replacement = false\n");
    REQUIRE(albedoOf(off, FLOOR).has_value());
    CHECK(albedoOf(off, FLOOR)->r == original->r);
    CHECK(albedoOf(off, FLOOR)->g == original->g);
    CHECK(albedoOf(off, FLOOR)->b == original->b);
}

TEST_CASE("UTA-0721: a map's own folder names a texture whole and that wins", "[ubake][replacement]") {
    const TempDir dir;
    const fs::path folder = dir.path() / "replacements";
    put(folder / "dm-fixture" / "floor.png", solidPng(4, 4, {0, 0, 255, 255}));
    REQUIRE_FALSE(isRed(*albedoOf(baked(dir.path(), folder), FLOOR)));
    put(folder / "DM-Fixture" / "dm-fixture.Floor.png", solidPng(4, 4, {255, 0, 0, 255}));
    CHECK(isRed(*albedoOf(baked(dir.path(), folder), FLOOR)));
    // Another map's folder is not this one's.
    const fs::path other = dir.path() / "other";
    put(other / "dm-other" / "dm-fixture.floor.png", solidPng(4, 4, {255, 0, 0, 255}));
    CHECK_FALSE(isRed(*albedoOf(baked(dir.path(), other), FLOOR)));
}

TEST_CASE("UTA-0181: a replacement is stored as an upscale of the original", "[ubake][replacement]") {
    // INV-3. The spec's figures, on the pure function the bake calls.
    using uta::umat::replacementFactor;
    CHECK(replacementFactor(64, 64, 64, 64, 4) == 1);
    CHECK(replacementFactor(64, 64, 128, 128, 4) == 2);   // a 100x100 PNG, stretched to 128
    CHECK(replacementFactor(64, 64, 1024, 512, 4) == 4);  // 256x256
    CHECK(replacementFactor(64, 64, 16, 16, 4) == 1);
    CHECK(replacementFactor(64, 64, 1024, 512, 2) == 2);  // 128x128

    // And in a bake: the fixture's Floor is 4x4, so a 6x6 PNG (8 after the
    // stretch) is stored at 8 with source 4 -- factor 2, where recording the
    // PNG's own size would read factor 1.
    const TempDir dir;
    const fs::path folder = dir.path() / "replacements";
    put(folder / "dm-fixture" / "floor.png", solidPng(6, 6, {255, 0, 0, 255}));
    const BakeResult result = baked(dir.path(), folder);
    const auto* base = baseOf(result, FLOOR);
    REQUIRE(base != nullptr);
    CHECK(base->width == 8);
    CHECK(base->height == 8);
    CHECK(base->sourceWidth == 4);
    CHECK(base->sourceHeight == 4);
}

TEST_CASE("UTA-0181: a replacement keeps its own alpha", "[ubake][replacement]") {
    // INV-4. Wall has an opaque and a masked variant. A fully transparent red
    // picture leaves the masked one no opaque pixel, so its albedo falls back
    // to the default; the opaque one is red.
    const TempDir dir;
    const fs::path folder = dir.path() / "replacements";
    put(folder / "dm-fixture" / "base.wall.png", solidPng(4, 4, {255, 0, 0, 0}));
    const BakeResult result = baked(dir.path(), folder);
    const auto opaque = albedoOf(result, "dm-fixture.base.wall");
    const auto masked = albedoOf(result, "dm-fixture.base.wall#masked");
    REQUIRE(opaque.has_value());
    REQUIRE(masked.has_value());
    CHECK(isRed(*opaque));
    CHECK_FALSE(isRed(*masked));
}

TEST_CASE("UTA-0181: a bad replacement leaves the original", "[ubake][replacement]") {
    // INV-5, in a bake: it neither refuses the bake nor draws anything else.
    const TempDir dir;
    const fs::path folder = dir.path() / "replacements";
    const auto original = albedoOf(baked(dir.path(), {}), FLOOR);
    REQUIRE(original.has_value());
    const fs::path bad = folder / "dm-fixture" / "floor.png";
    std::vector<std::byte> png = solidPng(8, 8, {255, 0, 0, 255});
    png.resize(png.size() / 2);
    put(bad, png);
    const BakeResult result = baked(dir.path(), folder);
    REQUIRE(result.skippedReplacements.size() == 1);
    CHECK(result.skippedReplacements.front().file == bad);
    const auto kept = albedoOf(result, FLOOR);
    REQUIRE(kept.has_value());
    CHECK(kept->r == original->r);
    CHECK(kept->g == original->g);
    CHECK(kept->b == original->b);
}

TEST_CASE("UTA-0181: two files for one texture use neither", "[ubake][replacement]") {
    // INV-6.
    const TempDir dir;
    const fs::path folder = dir.path() / "replacements";
    put(folder / "dm-fixture" / "Floor.png", solidPng(4, 4, {255, 0, 0, 255}));
    put(folder / "dm-fixture" / "floor.png", solidPng(4, 4, {0, 0, 255, 255}));
    std::size_t files = 0;
    for ([[maybe_unused]] const auto& entry : fs::directory_iterator(folder / "dm-fixture")) ++files;
    if (files != 2) SKIP("this file system folds Floor.png and floor.png into one file");
    const BakeResult result = baked(dir.path(), folder);
    CHECK(result.skippedReplacements.size() == 2);
    REQUIRE(albedoOf(result, FLOOR).has_value());
    CHECK_FALSE(isRed(*albedoOf(result, FLOOR)));
    CHECK(albedoOf(result, FLOOR)->b < 0.99);
}

TEST_CASE("UTA-0181: the bake looks in no folder by itself", "[ubake][replacement]") {
    // INV-7. The player's data directory, wherever this platform puts it,
    // holds a replacement; a bake given no folder must not find it.
    const TempDir dir;
    const EnvScope xdg("XDG_DATA_HOME", uta::fs::utf8(dir.path() / "xdg"));
    const EnvScope appdata("APPDATA", uta::fs::utf8(dir.path() / "appdata"));
    const auto data = uta::fs::dataDirectory();
    REQUIRE(data.has_value());
    put(*data / "replacements" / "dm-fixture" / "floor.png", solidPng(4, 4, {255, 0, 0, 255}));
    // Seen when the folder is given, so the file is where a player's would be.
    const auto given = albedoOf(baked(dir.path(), *data / "replacements"), FLOOR);
    REQUIRE(given.has_value());
    REQUIRE(isRed(*given));
    const auto notGiven = albedoOf(baked(dir.path(), {}), FLOOR);
    REQUIRE(notGiven.has_value());
    CHECK_FALSE(isRed(*notGiven));
}
