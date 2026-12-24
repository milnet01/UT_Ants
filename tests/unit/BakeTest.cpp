// UTA-0011's baker cases: one bake, its name, and its cache.
//
// docs/specs/UTA-0011-map-baker.md SS 7: INV-1 to INV-4, INV-7 to INV-10,
// INV-13, INV-14, INV-16 and INV-17. The fixtures are BakeFixture.h's. Cases
// about what a bake makes go through detail::bake with an in-memory resolver;
// cases about the name or the cache use a synthetic install on disk.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator, so
// a name carrying one silently matches nothing when run by name.

#include "BakeFixture.h"

#include "core/FileSystem.h"
#include "core/Jobs.h"
#include "core/Sha256.h"
#include "support/UnrealPackageBuilder.h"
#include "ubake/Bake.h"
#include "ubake/Install.h"
#include "ubake/Name.h"
#include "ubake/SurfaceRays.h"
#include "ubundle/Bundle.h"
#include "umap/Build.h"
#include "umat/Fingerprint.h"
#include "umat/Library.h"
#include "upkg/Geometry.h"
#include "upkg/Package.h"
#include "upkg/Texture.h"
#include "urecipe/Recipe.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <limits>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;
using namespace uta::test::bake;
using uta::ErrorCode;
using uta::JobSystem;
using uta::ubake::BakeRequest;
using uta::ubake::BakeResult;
using uta::ubake::Install;
using uta::ubake::NameInputs;
using uta::ubake::Verdict;
using uta::upkg::Package;
using uta::upkg::PackageResolver;
namespace detail = uta::ubake::detail;

namespace {

const detail::CuratedLookup NOTHING_CURATED =
    [](std::uint64_t) -> const uta::umat::CuratedOverride* { return nullptr; };

/// For a map that names no other package's content.
const PackageResolver NOTHING_AVAILABLE =
    [](std::string_view) -> uta::Result<const Package*> { return nullptr; };

uta::Result<BakeResult> bakeBytes(const std::vector<std::uint8_t>& bytes,
                                  const PackageResolver& resolver, JobSystem& jobs,
                                  const detail::CuratedLookup& curated = NOTHING_CURATED) {
    const auto map = Package::open(uta::test::asBytes(bytes));
    REQUIRE(map.has_value());
    return detail::bake(*map, MAP_NAME, resolver, jobs, curated, uta::umat::TEXTURE_BUDGET_BYTES);
}

BakeResult baked(const std::vector<std::uint8_t>& bytes, const PackageResolver& resolver,
                 JobSystem& jobs, const detail::CuratedLookup& curated = NOTHING_CURATED) {
    auto result = bakeBytes(bytes, resolver, jobs, curated);
    if (!result.has_value()) FAIL("the bake was refused: " << result.error().message());
    return std::move(*result);
}

std::vector<std::string> idsOf(const BakeResult& result) {
    std::vector<std::string> ids;
    REQUIRE(result.bundle.materials.has_value());
    for (const auto& record : *result.bundle.materials) ids.push_back(record.id);
    return ids;
}

/// Hex written here rather than borrowed from ubake, so INV-4 compares two
/// implementations of the name's last step and not one with itself.
std::string hexOf(const std::array<std::byte, 32>& digest) {
    std::string out;
    for (const std::byte part : digest) {
        const auto value = std::to_integer<unsigned>(part);
        out += "0123456789abcdef"[value >> 4];
        out += "0123456789abcdef"[value & 0xFU];
    }
    return out;
}

std::string nameIn(const fs::path& root, const fs::path& map,
                   const uta::urecipe::Recipe* recipe = nullptr) {
    auto install = Install::open(root);
    REQUIRE(install.has_value());
    const auto name = uta::ubake::bakeName(map, *install, recipe);
    if (!name.has_value()) FAIL("no name: " << name.error().message());
    return *name;
}

/// Flips one bit in the last byte of the export named `exportName` -- one
/// changed byte, and a package that still opens.
void changeOneByte(const fs::path& file, std::string_view exportName) {
    auto bytes = uta::fs::readFile(file);
    REQUIRE(bytes.has_value());
    std::size_t at = 0;
    {
        const auto package = Package::open(*bytes);
        REQUIRE(package.has_value());
        bool found = false;
        for (const uta::upkg::ExportEntry& entry : package->exports()) {
            if (package->name(entry.objectName).value_or("") == exportName) {
                at = entry.serialOffset + entry.serialSize - 1;
                found = true;
            }
        }
        REQUIRE(found);
    }
    (*bytes)[at] ^= std::byte{0x01};
    REQUIRE(uta::fs::writeFileAtomically(file, *bytes).has_value());
}

BakeRequest requestFor(const fs::path& install, const fs::path& map, const fs::path& outDir) {
    BakeRequest request;
    request.install = install;
    request.map = map;
    request.outDir = outDir;
    return request;
}

} // namespace

TEST_CASE("the same map bakes to the same bytes on any worker count", "[ubake][bake]") {
    // INV-1.
    const TempDir dir;
    const fs::path install = dir.path() / "install";
    const fs::path map = writeInstall(install, standardFixture());

    std::vector<std::string> names;
    std::vector<std::vector<std::byte>> files;
    for (const unsigned workers : {1U, 4U}) {
        JobSystem jobs(workers);
        const auto outcome = uta::ubake::bakeToDirectory(
            requestFor(install, map, dir.path() / ("out-" + std::to_string(workers))), jobs);
        REQUIRE(outcome.has_value());
        REQUIRE(outcome->verdict == Verdict::Written);
        names.push_back(outcome->name);
        auto bytes = uta::fs::readFile(outcome->path);
        REQUIRE(bytes.has_value());
        files.push_back(std::move(*bytes));
    }
    CHECK(names[0] == names[1]);
    CHECK(files[0] == files[1]);

    // Equal bytes prove little if nothing was generated.
    const auto bundle = uta::ubundle::read(files[0]);
    REQUIRE(bundle.has_value());
    REQUIRE(bundle->textures.has_value());
    CHECK_FALSE(bundle->textures->empty());
}

TEST_CASE("the bake asks only for packages in the closure its name covers", "[ubake][bake]") {
    // INV-2. The fixture's texture lives in TexPkg and its actor's class in
    // ActorPkg, so both routes a bake takes into another package are taken.
    const Fixture fixture = standardFixture();
    MemoryPackages packages = memoryPackagesFor(fixture);
    const PackageResolver inner = packages.resolver();
    std::set<std::string> asked;
    const PackageResolver recording = [&](std::string_view name) {
        asked.emplace(name);
        return inner(name);
    };

    const std::vector<std::uint8_t> bytes = fixture.map.build();
    const auto map = Package::open(uta::test::asBytes(bytes));
    REQUIRE(map.has_value());
    const auto closure = detail::closure(*map, inner);
    REQUIRE(closure.has_value());

    JobSystem jobs(2);
    const auto result = detail::bake(*map, MAP_NAME, recording, jobs, NOTHING_CURATED,
                                     uta::umat::TEXTURE_BUDGET_BYTES);
    REQUIRE(result.has_value());
    CHECK(asked.contains("texpkg"));
    CHECK(asked.contains("actorpkg"));
    for (const std::string& name : asked) {
        INFO("asked for: " << name);
        CHECK(std::binary_search(closure->begin(), closure->end(), name));
    }
}

TEST_CASE("the name changes when any one input changes", "[ubake][name]") {
    // INV-3.
    const Fixture fixture = standardFixture();

    SECTION("a byte of the map") {
        const TempDir dir;
        const fs::path map = writeInstall(dir.path(), fixture);
        const std::string before = nameIn(dir.path(), map);
        changeOneByte(map, "WallPal");
        CHECK(nameIn(dir.path(), map) != before);
    }

    SECTION("a byte of a closure package") {
        const TempDir dir;
        const fs::path map = writeInstall(dir.path(), fixture);
        const std::string before = nameIn(dir.path(), map);
        changeOneByte(dir.path() / "Textures" / "TexPkg.utx", "PlatePal");
        CHECK(nameIn(dir.path(), map) != before);
    }

    SECTION("a byte of a closure package that shares the map's name") {
        // UTA-0719: it was taken for the map itself and left out. The map is
        // outside the install, or it would shadow the package.
        const TempDir dir, elsewhere;
        const fs::path map = elsewhere.path() / "TexPkg.unr";
        fs::copy_file(writeInstall(dir.path(), fixture), map);
        const std::string before = nameIn(dir.path(), map);
        changeOneByte(dir.path() / "Textures" / "TexPkg.utx", "PlatePal");
        CHECK(nameIn(dir.path(), map) != before);
    }

    SECTION("the baker version") {
        NameInputs inputs;
        inputs.bakerVersion = uta::ubake::bakerVersion();
        inputs.mapName = std::string(MAP_NAME);
        NameInputs bumped = inputs;
        bumped.bakerVersion[1] = static_cast<char>(bumped.bakerVersion[1] + 1); // r1 -> r2
        CHECK(detail::bakeNameOf(bumped) != detail::bakeNameOf(inputs));
    }

    SECTION("a closure package going from absent or unopenable to present") {
        const TempDir dir;
        const fs::path map = writeInstall(dir.path(), fixture);
        const fs::path actorPkg = dir.path() / "System" / "ActorPkg.u";
        const std::string present = nameIn(dir.path(), map);
        fs::remove(actorPkg);
        const std::string absent = nameIn(dir.path(), map);
        writeFile(actorPkg, {'n', 'o', 't', ' ', 'a', ' ', 'p', 'k', 'g'});
        const std::string broken = nameIn(dir.path(), map);
        CHECK(absent != present);
        CHECK(broken != present);
        // SS 4.4 item 5: both enter the name as the name and 0x00.
        CHECK(broken == absent);
    }
}

TEST_CASE("bakeNameOf is the SHA-256 of the byte string SS 4.4 defines", "[ubake][name]") {
    // INV-4, assembled literally. The closure is given out of order and one
    // entry is absent.
    std::array<std::byte, 32> mapDigest{};
    std::array<std::byte, 32> abDigest{};
    mapDigest.fill(std::byte{0x11});
    abDigest.fill(std::byte{0x22});

    NameInputs inputs;
    inputs.bakerVersion = "r1-f3-l0123456789abcdef";
    inputs.mapName = "dm-x";
    inputs.mapDigest = mapDigest;
    inputs.closure = {{"c", std::nullopt}, {"ab", abDigest}};

    std::string expected = "uta-bake-name-2\n";
    expected += "r1-f3-l0123456789abcdef\n";
    expected += '\0'; // no recipe
    expected += std::string(4, '\0'); // UTA-0181: no replacements
    expected += "dm-x\n";
    for (const std::byte part : mapDigest) expected += static_cast<char>(part);
    expected += "ab\n";
    expected += '\x01';
    for (const std::byte part : abDigest) expected += static_cast<char>(part);
    expected += "c\n";
    expected += '\0';

    const auto digest =
        uta::sha256(std::as_bytes(std::span<const char>(expected.data(), expected.size())));
    CHECK(detail::bakeNameOf(inputs) == hexOf(digest));

    // {a, bc} with the same digests: a dropped separator would make the two
    // closures one string.
    NameInputs other = inputs;
    other.closure = {{"bc", std::nullopt}, {"a", abDigest}};
    CHECK(detail::bakeNameOf(other) != detail::bakeNameOf(inputs));
}

TEST_CASE("UTA-0113 INV-4: a recipe enters the name as 0x01 and its bake digest", "[ubake][name]") {
    // The byte string of the case above with item 3 replaced.
    std::array<std::byte, 32> mapDigest{};
    std::array<std::byte, 32> recipeDigest{};
    mapDigest.fill(std::byte{0x11});
    recipeDigest.fill(std::byte{0x33});

    NameInputs inputs;
    inputs.bakerVersion = "r1-f3-l0123456789abcdef";
    inputs.mapName = "dm-x";
    inputs.mapDigest = mapDigest;
    inputs.recipeDigest = recipeDigest;

    std::string expected = "uta-bake-name-2\n";
    expected += "r1-f3-l0123456789abcdef\n";
    expected += '\x01';
    for (const std::byte part : recipeDigest) expected += static_cast<char>(part);
    expected += std::string(4, '\0'); // UTA-0181: no replacements
    expected += "dm-x\n";
    for (const std::byte part : mapDigest) expected += static_cast<char>(part);

    const auto digest =
        uta::sha256(std::as_bytes(std::span<const char>(expected.data(), expected.size())));
    CHECK(detail::bakeNameOf(inputs) == hexOf(digest));
}

TEST_CASE("UTA-0113 INV-4: a recipe renames a bake and one bake digest gives one name", "[ubake][name]") {
    const TempDir dir;
    const fs::path map = writeInstall(dir.path(), standardFixture());

    uta::urecipe::Recipe recipe;
    recipe.map = std::string(MAP_NAME);
    uta::urecipe::MaterialAssignment floor;
    floor.texture = "dm-fixture.floor";
    floor.metallic = true;
    recipe.materials = {floor};

    // Only the friendly name differs, so the bake digest does not.
    uta::urecipe::Recipe renamed = recipe;
    renamed.friendlyName = "a friendlier name";
    uta::urecipe::Recipe other = recipe;
    other.materials[0].metallic = false;

    const std::string none = nameIn(dir.path(), map);
    const std::string with = nameIn(dir.path(), map, &recipe);
    CHECK(with != none);
    CHECK(nameIn(dir.path(), map, &renamed) == with);
    CHECK(nameIn(dir.path(), map, &other) != with);
}

TEST_CASE("UTA-0113 INV-5: a recipe applies after the library field by field", "[ubake][bake]") {
    // The library makes every material emissive; the recipe sets only the
    // floor's metallic and upscale. The floor keeps the library's glow.
    const Fixture fixture = standardFixture();
    uta::umat::CuratedOverride glowing;
    glowing.emissive = true;
    glowing.emissiveThreshold = 0;
    const detail::CuratedLookup library = [&](std::uint64_t) { return &glowing; };

    uta::urecipe::Recipe recipe;
    recipe.map = std::string(MAP_NAME);
    uta::urecipe::MaterialAssignment floor;
    floor.texture = "dm-fixture.floor";
    floor.metallic = true;
    floor.upscale = 1;
    uta::urecipe::MaterialAssignment unused;
    unused.texture = "otherpkg.nothing";
    unused.metallic = true;
    recipe.materials = {unused, floor};

    JobSystem jobs(2);
    const auto bakeWith = [&](const uta::urecipe::Recipe* given) {
        MemoryPackages packages = memoryPackagesFor(fixture);
        const std::vector<std::uint8_t> bytes = fixture.map.build(); // Package::open views them
        const auto mapPackage = Package::open(uta::test::asBytes(bytes));
        REQUIRE(mapPackage.has_value());
        auto result = detail::bake(*mapPackage, MAP_NAME, packages.resolver(), jobs, library,
                                   uta::umat::TEXTURE_BUDGET_BYTES, nullptr, uta::umat::isFlame, given);
        if (!result.has_value()) FAIL("the bake was refused: " << result.error().message());
        return std::move(*result);
    };
    const auto textureNamed = [](const BakeResult& result, std::string_view name) {
        REQUIRE(result.bundle.textures.has_value());
        const auto& textures = *result.bundle.textures;
        const auto found = std::ranges::find(textures, name, &uta::ubundle::CompressedTexture::name);
        return found == textures.end() ? nullptr : &*found;
    };

    const BakeResult plain = bakeWith(nullptr);
    const BakeResult withRecipe = bakeWith(&recipe);

    REQUIRE(withRecipe.bundle.materials.has_value());
    for (const auto& record : *withRecipe.bundle.materials) {
        INFO("material: " << record.id);
        CHECK(record.metallic == (record.id == "dm-fixture.floor"));
        // The library's emissive survives the recipe's metallic.
        CHECK(textureNamed(withRecipe, record.id + ":emit") != nullptr);
    }

    // upscale is set directly: 1 draws the floor at its own size, where the
    // bake without a recipe enlarges it.
    const auto* const before = textureNamed(plain, "dm-fixture.floor:base");
    const auto* const after = textureNamed(withRecipe, "dm-fixture.floor:base");
    REQUIRE(before != nullptr);
    REQUIRE(after != nullptr);
    REQUIRE(before->width > before->sourceWidth);
    CHECK(after->width == after->sourceWidth);

    CHECK(plain.recipeUnused.empty());
    CHECK(withRecipe.recipeUnused == std::vector<std::string>{"otherpkg.nothing"});
}

TEST_CASE("bakerVersion names the revision and the format and the library digest",
          "[ubake][name]") {
    // SS 4.3's layout, re-derived here. UTA-0008 SS 10 binds to the format
    // being in it and UTA-0010 SS 4.6 to the library digest being in it.
    std::string digest;
    const std::uint64_t library = uta::umat::libraryDigest();
    for (int shift = 60; shift >= 0; shift -= 4) digest += "0123456789abcdef"[(library >> shift) & 0xFU];
    const std::string expected = "r" + std::to_string(uta::ubake::BAKER_REVISION) + "-f"
                                 + std::to_string(uta::ubundle::FORMAT_VERSION) + "-l" + digest;
    CHECK(uta::ubake::bakerVersion() == expected);
}

TEST_CASE("a material takes the curated entry for its picture and no other", "[ubake][bake]") {
    // INV-7. The lookup answers for the Floor texture's own fingerprint and
    // for nothing else.
    const Fixture fixture = standardFixture();
    const Picture floor = picture(2);
    std::vector<std::byte> indices;
    for (const std::uint8_t index : floor.indices) indices.push_back(static_cast<std::byte>(index));
    uta::upkg::Mip mip;
    mip.pixels = indices;
    mip.width = floor.width;
    mip.height = floor.height;
    uta::upkg::Palette palette;
    for (const auto& colour : floor.palette)
        palette.entries.push_back({colour[0], colour[1], colour[2], colour[3]});
    const auto key = uta::umat::pictureFingerprint(mip, palette);
    REQUIRE(key.has_value());

    uta::umat::CuratedOverride metal;
    metal.metallic = true;
    std::set<std::uint64_t> asked;
    std::mutex asking; // UTA-0148: the bake calls the lookup from several threads
    const detail::CuratedLookup lookup =
        [&](std::uint64_t fingerprint) -> const uta::umat::CuratedOverride* {
        const std::scoped_lock hold(asking);
        asked.insert(fingerprint);
        return fingerprint == *key ? &metal : nullptr;
    };

    JobSystem jobs(2);
    MemoryPackages packages = memoryPackagesFor(fixture);
    const BakeResult curated = baked(fixture.map.build(), packages.resolver(), jobs, lookup);
    CHECK(asked.contains(*key));
    REQUIRE(curated.bundle.materials.has_value());
    REQUIRE(curated.bundle.materials->size() == STANDARD_MATERIALS.size());
    for (const auto& record : *curated.bundle.materials) {
        INFO("material: " << record.id);
        CHECK(record.metallic == (record.id == "dm-fixture.floor"));
    }

    MemoryPackages again = memoryPackagesFor(fixture);
    const BakeResult plain = baked(fixture.map.build(), again.resolver(), jobs);
    REQUIRE(plain.bundle.materials.has_value());
    for (const auto& record : *plain.bundle.materials) {
        INFO("material: " << record.id);
        CHECK_FALSE(record.metallic);
    }
}

TEST_CASE("the surfaces decide which variants a texture gets", "[ubake][bake]") {
    // INV-8: three surfaces over two textures. Beta's surface carries flags
    // other than PF_Masked, so a test of the wrong bit would make it masked.
    MapBuilder map;
    const std::int32_t alpha = map.addTexture(TextureSpec{"Alpha", "", picture(4), false});
    const std::int32_t beta = map.addTexture(TextureSpec{"Beta", "", picture(5), false});
    map.addSurface(alpha, MASKED).addSurface(alpha).addSurface(beta, 0x00000001u | 0x00000004u);

    JobSystem jobs(2);
    const BakeResult result = baked(map.build(), NOTHING_AVAILABLE, jobs);
    CHECK(idsOf(result)
          == std::vector<std::string>{"dm-fixture.alpha", "dm-fixture.alpha#masked",
                                      "dm-fixture.beta"});
    CHECK(result.skipped.empty());
}

TEST_CASE("UTA-0581: more variants than are made at once all come out in id order on any worker count",
          "[ubake][bake]") {
    // Four variants are made at once; eleven here, so each lane makes several
    // and they finish out of order. Tex2 and Tex6 are also masked.
    MapBuilder map;
    std::vector<std::string> expected;
    for (std::uint8_t k = 0; k < 9; ++k) {
        const std::string name = "Tex" + std::to_string(k);
        const std::int32_t reference =
            map.addTexture(TextureSpec{name, "", picture(static_cast<std::uint8_t>(k + 1)), false});
        map.addSurface(reference);
        expected.push_back("dm-fixture.tex" + std::to_string(k));
        if (k == 2 || k == 6) {
            map.addSurface(reference, MASKED);
            expected.push_back("dm-fixture.tex" + std::to_string(k) + "#masked");
        }
    }
    for (const unsigned workers : {1U, 4U}) {
        INFO("workers: " << workers);
        JobSystem jobs(workers);
        const BakeResult result = baked(map.build(), NOTHING_AVAILABLE, jobs);
        CHECK(idsOf(result) == expected);
        CHECK(result.skipped.empty());
    }
}

TEST_CASE("UTA-0314: a texture's own bMasked masks every surface wearing it", "[ubake][bake]") {
    // DM-Agony's genfx.Mask.moss2 is bMasked and no surface wearing it carries
    // PF_Masked; the original draws its index-0 texels see-through. Wall is not
    // bMasked, so a rule masking every texture would mask it too.
    MapBuilder map;
    TextureSpec moss{"Moss", "", picture(4), false};
    moss.masked = true;
    const std::int32_t mossRef = map.addTexture(moss);
    const std::int32_t wall = map.addTexture(TextureSpec{"Wall", "", picture(5), false});
    map.addSurface(mossRef).addSurface(wall);

    JobSystem jobs(2);
    const BakeResult result = baked(map.build(), NOTHING_AVAILABLE, jobs);
    CHECK(idsOf(result) == std::vector<std::string>{"dm-fixture.moss#masked", "dm-fixture.wall"});
    REQUIRE(result.bundle.geometry.has_value());
    REQUIRE(result.bundle.geometry->batches.size() == 2);
    for (const auto& batch : result.bundle.geometry->batches) {
        INFO("batch material " << batch.material);
        CHECK(((batch.polyFlags & MASKED) != 0) == (batch.material == "dm-fixture.moss#masked"));
    }
}

TEST_CASE("UTA-0040 INV-3: an opaque variant carries its depth and a masked one none", "[ubake][bake]") {
    // Alpha is named by a masked and an unmasked surface. Every picture's
    // curated entry sets a depth, so the opaque record's value can only come
    // from the material, and the masked record's 0 only from the variant rule.
    MapBuilder map;
    const std::int32_t alpha = map.addTexture(TextureSpec{"Alpha", "", picture(4), false});
    map.addSurface(alpha, MASKED).addSurface(alpha);
    uta::umat::CuratedOverride deep;
    deep.parallaxDepth = 20;
    const detail::CuratedLookup lookup = [&](std::uint64_t) -> const uta::umat::CuratedOverride* { return &deep; };

    JobSystem jobs(2);
    const BakeResult curated = baked(map.build(), NOTHING_AVAILABLE, jobs, lookup);
    REQUIRE(curated.bundle.materials.has_value());
    REQUIRE(curated.bundle.materials->size() == 2);
    CHECK((*curated.bundle.materials)[0].id == "dm-fixture.alpha");
    CHECK((*curated.bundle.materials)[0].parallaxDepth == 20);
    CHECK((*curated.bundle.materials)[1].id == "dm-fixture.alpha#masked");
    CHECK((*curated.bundle.materials)[1].parallaxDepth == 0);

    const BakeResult plain = baked(map.build(), NOTHING_AVAILABLE, jobs);
    REQUIRE(plain.bundle.materials.has_value());
    REQUIRE(plain.bundle.materials->size() == 2);
    CHECK((*plain.bundle.materials)[0].parallaxDepth == uta::umat::GENERATED_PARALLAX_DEPTH);
    CHECK((*plain.bundle.materials)[1].parallaxDepth == 0);
}

TEST_CASE("UTA-0155: a texture whose palette lives in another package is made", "[ubake][bake]") {
    // 175 of the reference install's textures import their palette, among them
    // DM-Deck16]['s acid, hubeffects.goop3. The map imports FluidTex.Goo, and
    // Goo's palette is FluidPal.GooPal.
    TextureSpec goo;
    goo.name = "Goo";
    goo.picture = picture(6);
    goo.paletteFrom = "FluidPal";
    MapBuilder map;
    map.addSurface(map.importTexture("FluidTex", "", "Goo"));
    JobSystem jobs(2);

    SECTION("with the palette's package in the install") {
        MemoryPackages packages;
        packages.add("fluidtex", texturePackage({goo}));
        packages.add("fluidpal", palettePackage({goo}));
        const BakeResult result = baked(map.build(), packages.resolver(), jobs);
        for (const auto& skipped : result.skipped) INFO("skipped " << skipped.material << ": " << skipped.reason);
        CHECK(result.skipped.empty());
        CHECK(idsOf(result) == std::vector<std::string>{"fluidtex.goo"});
        REQUIRE(result.bundle.textures.has_value());
        CHECK(std::ranges::any_of(*result.bundle.textures,
                                  [](const auto& texture) { return texture.name == "fluidtex.goo:base"; }));
    }

    SECTION("without it, the texture is skipped and the reason names the package") {
        MemoryPackages packages;
        packages.add("fluidtex", texturePackage({goo}));
        const BakeResult result = baked(map.build(), packages.resolver(), jobs);
        REQUIRE(result.skipped.size() == 1);
        CHECK(result.skipped[0].material == "fluidtex.goo");
        INFO("reason: " << result.skipped[0].reason);
        CHECK(result.skipped[0].reason.find("fluidpal") != std::string::npos);
    }
}

TEST_CASE("UTA-0155: a procedural texture with no pixels of its own is made from its SourceTexture",
          "[ubake][bake]") {
    // DM-Deck16]['s acid, hubeffects.goop3, is a WetTexture whose level stores
    // no pixels and whose SourceTexture is genfluid.Water.r6000w2 -- the shape
    // of most of the reference install's WetTexture, IceTexture and
    // ScriptedTexture exports. The user chose a still picture from the source
    // (2026-09-14); moving it is UTA-0105's.
    const Picture waterPicture = picture(7);
    const auto fingerprintOf = [](const Picture& shown) {
        std::vector<std::byte> indices;
        for (const std::uint8_t index : shown.indices) indices.push_back(static_cast<std::byte>(index));
        uta::upkg::Mip mip;
        mip.pixels = indices;
        mip.width = shown.width;
        mip.height = shown.height;
        uta::upkg::Palette palette;
        for (const auto& colour : shown.palette) palette.entries.push_back({colour[0], colour[1], colour[2], colour[3]});
        const auto key = uta::umat::pictureFingerprint(mip, palette);
        REQUIRE(key.has_value());
        return *key;
    };
    const std::uint64_t waterKey = fingerprintOf(waterPicture);
    // Goo's own colours. UTA-0177: the mean, (115, 115, 115), is nearest the
    // third, and neither end is -- so a fill taking an end, or the first
    // entry, is told apart from one taking the mean.
    Picture gooPicture = picture(8);
    gooPicture.palette = {{0, 0, 0, 255}, {100, 100, 100, 255}, {110, 110, 110, 255}, {250, 250, 250, 255}};

    // FluidTex: Water, a plain texture, and Goo, a WetTexture storing no pixels.
    const auto fluidTex = [&](bool namesItsSource, bool sourceHasPixels = true) {
        Packer packer;
        TextureSpec water;
        water.name = "Water";
        water.picture = waterPicture;
        water.emptyLevel = !sourceHasPixels;
        const std::int32_t waterReference = packer.addTexture(water);
        TextureSpec goo;
        goo.name = "Goo";
        goo.picture = gooPicture; // its size and palette only: the level stores no pixels
        goo.className = "WetTexture";
        goo.emptyLevel = true;
        if (namesItsSource) goo.sourceTexture = waterReference;
        packer.addTexture(goo);
        return packer.build();
    };
    MapBuilder map;
    map.addSurface(map.importTexture("FluidTex", "", "Goo", "WetTexture"));
    JobSystem jobs(2);
    std::set<std::uint64_t> asked;
    std::mutex asking; // UTA-0148: the bake calls the lookup from several threads
    const detail::CuratedLookup recording = [&](std::uint64_t fingerprint) -> const uta::umat::CuratedOverride* {
        const std::scoped_lock hold(asking);
        asked.insert(fingerprint);
        return nullptr;
    };

    SECTION("naming its source, it wears the source's picture") {
        MemoryPackages packages;
        packages.add("fluidtex", fluidTex(true));
        const BakeResult result = baked(map.build(), packages.resolver(), jobs, recording);
        for (const auto& skipped : result.skipped) INFO("skipped " << skipped.material << ": " << skipped.reason);
        CHECK(result.skipped.empty());
        CHECK(idsOf(result) == std::vector<std::string>{"fluidtex.goo"});
        // Only the source's picture can have been fingerprinted: Goo stores none.
        CHECK(asked.contains(waterKey));
    }

    // UTA-0177's fill: every texel the entry nearest Goo's palette's mean.
    const auto flatKey = [&] {
        Picture flat = gooPicture;
        std::array<int, 3> sum{};
        for (const auto& colour : flat.palette)
            for (std::size_t c = 0; c < 3; ++c) sum[c] += colour[c];
        const auto count = static_cast<int>(flat.palette.size());
        std::size_t nearest = 0;
        int best = std::numeric_limits<int>::max();
        for (std::size_t i = 0; i < flat.palette.size(); ++i) {
            int distance = 0;
            for (std::size_t c = 0; c < 3; ++c) {
                const int d = flat.palette[i][c] - sum[c] / count;
                distance += d * d;
            }
            if (distance < best) {
                best = distance;
                nearest = i;
            }
        }
        std::fill(flat.indices.begin(), flat.indices.end(), static_cast<std::uint8_t>(nearest));
        return fingerprintOf(flat);
    };

    SECTION("UTA-0177: naming none, it is a flat fill of its own palette's mean colour") {
        // No engine gives a picture for one: SurrealEngine leaves a sourceless
        // WetTexture untouched. A flat fill from the texture's own colours is
        // what a player sees in place of magenta.
        MemoryPackages packages;
        packages.add("fluidtex", fluidTex(false));
        const BakeResult result = baked(map.build(), packages.resolver(), jobs, recording);
        for (const auto& skipped : result.skipped) INFO("skipped " << skipped.material << ": " << skipped.reason);
        CHECK(result.skipped.empty());
        CHECK(idsOf(result) == std::vector<std::string>{"fluidtex.goo"});

        CHECK(asked.contains(flatKey()));
    }

    SECTION("UTA-0177: naming a source that has no pixels either, it is the same flat fill") {
        // UnrealShare's DamageWet: its SourceTexture is a WaveTexture, which
        // stores no pixels, so there is no picture at either hop.
        MemoryPackages packages;
        packages.add("fluidtex", fluidTex(true, false));
        const BakeResult result = baked(map.build(), packages.resolver(), jobs, recording);
        for (const auto& skipped : result.skipped) INFO("skipped " << skipped.material << ": " << skipped.reason);
        CHECK(result.skipped.empty());
        CHECK(idsOf(result) == std::vector<std::string>{"fluidtex.goo"});
        CHECK(asked.contains(flatKey()));
    }
}

TEST_CASE("UTA-0176: a FireTexture sharing its palette's name is found by class and made", "[ubake][bake]") {
    // AS-Frigate's torches: NaliFX's SHANEFX group holds TORCHES2 the Palette
    // and then TORCHES2 the FireTexture, and by name alone the bake took the
    // Palette and skipped the torch for naming no palette. A FireTexture stores
    // no pixels; its still comes from its sparks.
    TextureSpec torch;
    torch.name = "Torch";
    torch.group = "ShaneFX";
    torch.picture = picture(9); // its size; the level stores no pixels
    torch.picture.palette.clear(); // a fire's palette spans every heat, 0 to 255
    for (int heat = 0; heat < 256; ++heat)
        torch.picture.palette.push_back({std::uint8_t(heat), std::uint8_t(heat / 2), 0, 255});
    torch.className = "FireTexture";
    torch.emptyLevel = true;
    torch.paletteSharesName = true;
    torch.sparks = {{0, 200, 1, 3, 0, 0, 0, 0}}; // Burn, at (1, 3)
    torch.renderHeat = 226;
    torch.rising = true;
    const auto naliFx = [](const TextureSpec& spec) {
        Packer packer;
        packer.addTexture(spec);
        return packer.build();
    };
    JobSystem jobs(2);

    SECTION("imported as a FireTexture, it is made from its own properties") {
        MapBuilder map;
        map.addSurface(map.importTexture("NaliFX", "ShaneFX", "Torch", "FireTexture"));
        // The picture made is what the curated library is asked about, so a
        // still that ignored bRising would be asked about the same picture twice.
        const auto pictureOf = [&](const TextureSpec& spec) {
            std::set<std::uint64_t> asked;
            std::mutex asking; // UTA-0148: the bake calls the lookup from several threads
            const detail::CuratedLookup recording = [&](std::uint64_t fingerprint) -> const uta::umat::CuratedOverride* {
                const std::scoped_lock hold(asking);
                asked.insert(fingerprint);
                return nullptr;
            };
            MemoryPackages packages;
            packages.add("nalifx", naliFx(spec));
            const BakeResult result = baked(map.build(), packages.resolver(), jobs, recording);
            for (const auto& skipped : result.skipped) UNSCOPED_INFO("skipped " << skipped.material << ": " << skipped.reason);
            CHECK(result.skipped.empty());
            CHECK(idsOf(result) == std::vector<std::string>{"nalifx.shanefx.torch"});
            return asked;
        };
        TextureSpec still = torch;
        still.rising = false;
        CHECK(pictureOf(torch) != pictureOf(still));
    }

    SECTION("imported as another class, nothing of that class is found") {
        MapBuilder map;
        map.addSurface(map.importTexture("NaliFX", "ShaneFX", "Torch", "Texture"));
        MemoryPackages packages;
        packages.add("nalifx", naliFx(torch));
        const BakeResult result = baked(map.build(), packages.resolver(), jobs);
        REQUIRE(result.skipped.size() == 1);
        INFO("reason: " << result.skipped[0].reason);
        CHECK(result.skipped[0].reason.find("holds no") != std::string::npos);
    }
}

TEST_CASE("a texture carrying a Format property is skipped and named", "[ubake][bake]") {
    // INV-9: one texture, baked without the property and with it.
    for (const bool format : {false, true}) {
        INFO("Format property: " << format);
        MapBuilder map;
        map.addSurface(map.addTexture(TextureSpec{"Wall", "", picture(1), format}));
        JobSystem jobs(2);
        const BakeResult result = baked(map.build(), NOTHING_AVAILABLE, jobs);
        if (!format) {
            CHECK(idsOf(result) == std::vector<std::string>{"dm-fixture.wall"});
            CHECK(result.skipped.empty());
        } else {
            CHECK(idsOf(result).empty());
            REQUIRE(result.bundle.textures.has_value());
            CHECK(result.bundle.textures->empty());
            REQUIRE(result.skipped.size() == 1);
            CHECK(result.skipped[0].material == "dm-fixture.wall");
            CHECK(result.skipped[0].reason.find("Format") != std::string::npos);
        }
    }
}

TEST_CASE("UTA-0692: a texture whose outer chain loops or runs past 16 objects is skipped", "[ubake][bake]") {
    // A surface may name any export, so a chain of plain objects stands in for
    // a texture and its groups. 16 deep is walked, and refused only for being
    // no texture; 17 deep, and a loop, are refused for the chain.
    enum class Chain { Sixteen, Seventeen, Loop };
    for (const Chain chain : {Chain::Sixteen, Chain::Seventeen, Chain::Loop}) {
        INFO("chain " << static_cast<int>(chain));
        MapBuilder map;
        std::int32_t last = map.addMember("Function", 0, "Link");
        if (chain == Chain::Loop) {
            last = map.addMember("Function", last + 1, "Link"); // its own outer
        } else {
            for (int depth = 1; depth < (chain == Chain::Sixteen ? 16 : 17); ++depth)
                last = map.addMember("Function", last, "Link");
        }
        map.addSurface(last);
        JobSystem jobs(2);
        const BakeResult result = baked(map.build(), NOTHING_AVAILABLE, jobs);
        REQUIRE(result.skipped.size() == 1);
        CHECK((result.skipped[0].reason.find("outer chain loops") != std::string::npos) == (chain != Chain::Sixteen));
    }
}

TEST_CASE("a cached bake is served and force or a bad header bakes over it", "[ubake][cache]") {
    // INV-10.
    const TempDir dir;
    const fs::path install = dir.path() / "install";
    const fs::path map = writeInstall(install, standardFixture());
    const fs::path outDir = dir.path() / "out";
    const std::string name = nameIn(install, map);
    const fs::path path = outDir / (name + ".utab");

    // A valid sixteen-byte header and nothing else.
    std::vector<std::byte> header;
    for (const char part : std::string_view("UTAB")) header.push_back(static_cast<std::byte>(part));
    for (int shift = 0; shift < 32; shift += 8)
        header.push_back(static_cast<std::byte>((uta::ubundle::FORMAT_VERSION >> shift) & 0xFFU));
    header.resize(uta::ubundle::HEADER_SIZE, std::byte{0});
    REQUIRE(uta::ubundle::readHeader(header).has_value());
    fs::create_directories(outDir);
    REQUIRE(uta::fs::writeFileAtomically(path, header).has_value());

    JobSystem jobs(2);
    BakeRequest request = requestFor(install, map, outDir);

    const auto cached = uta::ubake::bakeToDirectory(request, jobs);
    REQUIRE(cached.has_value());
    CHECK(cached->verdict == Verdict::Cached);
    CHECK_FALSE(cached->result.has_value());
    CHECK(uta::fs::readFile(path).value() == header);

    request.force = true;
    const auto forced = uta::ubake::bakeToDirectory(request, jobs);
    REQUIRE(forced.has_value());
    CHECK(forced->verdict == Verdict::Written);
    CHECK(uta::ubundle::read(uta::fs::readFile(path).value()).has_value());

    // A file whose header readHeader refuses is baked over without force.
    std::vector<std::byte> badMagic = header;
    badMagic[0] = std::byte{'X'};
    REQUIRE(uta::fs::writeFileAtomically(path, badMagic).has_value());
    request.force = false;
    const auto replaced = uta::ubake::bakeToDirectory(request, jobs);
    REQUIRE(replaced.has_value());
    CHECK(replaced->verdict == Verdict::Written);
    CHECK(uta::ubundle::read(uta::fs::readFile(path).value()).has_value());
}

TEST_CASE("the bake builds ROOM from the Model the level names", "[ubake][bake]") {
    // INV-13. The decoy is larger in every table and yields a different room
    // count, which is checked first, so a baker taking the largest Model is
    // one this fixture can see.
    Fixture fixture = standardFixture();
    fixture.map.addDecoyModel();
    const std::vector<std::uint8_t> bytes = fixture.map.build();
    const auto package = Package::open(uta::test::asBytes(bytes));
    REQUIRE(package.has_value());

    // The level's own Model and the decoy, by the names MapBuilder gives them.
    // The standard fixture's mover carries a third Model, its brush, which is
    // neither (UTA-0119 SS 7).
    std::vector<uta::upkg::Model> models;
    for (const uta::upkg::ExportEntry& entry : package->exports()) {
        if (package->objectName(entry.objectClass).value_or("") != "Model") continue;
        const std::string_view name = package->name(entry.objectName).value_or("");
        if (name != "Model0" && name != "Model1") continue;
        auto model = uta::upkg::readModel(*package, entry);
        REQUIRE(model.has_value());
        models.push_back(std::move(*model));
    }
    REQUIRE(models.size() == 2);
    CHECK(models[1].nodes.size() > models[0].nodes.size());
    CHECK(models[1].surfs.size() > models[0].surfs.size());
    const auto decoyRooms = uta::umap::buildRoomMap(models[1]);
    REQUIRE(decoyRooms.has_value());
    REQUIRE(decoyRooms->map.rooms.size() == MapBuilder::DECOY_ROOMS);

    JobSystem jobs(2);
    MemoryPackages packages = memoryPackagesFor(fixture);
    const BakeResult result = baked(bytes, packages.resolver(), jobs);
    REQUIRE(result.bundle.rooms.has_value());
    CHECK(result.bundle.rooms->rooms.size() == MapBuilder::ROOMS);
}

TEST_CASE("a map with no Level or no Model of its own is refused and named", "[ubake][bake]") {
    // INV-14.
    const auto refusedWith = [](const MapBuilder& map) {
        JobSystem jobs(1);
        const auto result = bakeBytes(map.build(), NOTHING_AVAILABLE, jobs);
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code() == ErrorCode::MalformedData);
        CHECK(result.error().message().find(MAP_NAME) != std::string_view::npos);
        return std::string(result.error().message());
    };

    MapBuilder map;
    map.addSurface(map.addTexture(TextureSpec{"Wall", "", picture(1), false}));
    map.addActorOfClass("ActorPkg", "Lamp");

    SECTION("no Level export") {
        CHECK(refusedWith(MapBuilder(map).setLevelCount(0)).find("no Level") != std::string::npos);
    }
    SECTION("two Level exports") {
        CHECK(refusedWith(MapBuilder(map).setLevelCount(2)).find("2 Level") != std::string::npos);
    }
    SECTION("a level naming no Model") {
        CHECK(refusedWith(MapBuilder(map).setModelTarget(MapBuilder::ModelTarget::Null)).find("names no Model")
              != std::string::npos);
    }
    SECTION("a level naming an export that is not a Model") {
        CHECK(refusedWith(MapBuilder(map).setModelTarget(MapBuilder::ModelTarget::NotAModel)).find("not Model")
              != std::string::npos);
    }
}

TEST_CASE("the written file is the name and .utab in the caller's directory", "[ubake][cache]") {
    // INV-16.
    const TempDir dir;
    const fs::path install = dir.path() / "install";
    const fs::path map = writeInstall(install, standardFixture());
    const fs::path outDir = dir.path() / "out";

    JobSystem jobs(2);
    const auto outcome = uta::ubake::bakeToDirectory(requestFor(install, map, outDir), jobs);
    REQUIRE(outcome.has_value());
    CHECK(outcome->verdict == Verdict::Written);
    CHECK(outcome->path == outDir / (outcome->name + ".utab"));
    CHECK(fs::is_regular_file(outcome->path));
    CHECK(outcome->name.size() == 64);
    CHECK(std::all_of(outcome->name.begin(), outcome->name.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    }));
    CHECK(outcome->name == nameIn(install, map));
}

TEST_CASE("every MATS record has maps and every map has a record", "[ubake][bake]") {
    // INV-17. The surfaces name the textures in DESCENDING id order, and
    // Gamma is skipped, so TEXS following surface order or a skip leaving a
    // record behind both show.
    MapBuilder map;
    const std::int32_t zeta = map.addTexture(TextureSpec{"Zeta", "", picture(6), false});
    const std::int32_t mu = map.addTexture(TextureSpec{"Mu", "", picture(7), false});
    const std::int32_t gamma = map.addTexture(TextureSpec{"Gamma", "", picture(9), true});
    const std::int32_t beta = map.addTexture(TextureSpec{"Beta", "", picture(8), false});
    map.addSurface(zeta).addSurface(mu).addSurface(gamma).addSurface(beta, MASKED).addSurface(beta);

    JobSystem jobs(2);
    const BakeResult result = baked(map.build(), NOTHING_AVAILABLE, jobs);
    const std::vector<std::string> ids = idsOf(result);
    CHECK(ids
          == std::vector<std::string>{"dm-fixture.beta", "dm-fixture.beta#masked", "dm-fixture.mu",
                                      "dm-fixture.zeta"});
    REQUIRE(result.skipped.size() == 1);
    CHECK(result.skipped[0].material == "dm-fixture.gamma");

    // TEXS: ascending by material, each material's maps in MapKind order.
    const std::vector<std::string_view> kinds = {"base", "normal", "rough", "height", "emit"};
    REQUIRE(result.bundle.textures.has_value());
    std::string previousId;
    std::size_t previousKind = 0;
    std::set<std::string> withBase;
    for (const auto& texture : *result.bundle.textures) {
        INFO("map: " << texture.name);
        const std::size_t colon = texture.name.find(':');
        REQUIRE(colon != std::string::npos);
        const std::string id = texture.name.substr(0, colon);
        const std::string kind = texture.name.substr(colon + 1);
        CHECK(std::find(ids.begin(), ids.end(), id) != ids.end());
        const auto found = std::find(kinds.begin(), kinds.end(), kind);
        REQUIRE(found != kinds.end());
        const auto kindIndex = static_cast<std::size_t>(found - kinds.begin());
        if (id == previousId) {
            CHECK(kindIndex > previousKind);
        } else {
            CHECK(id > previousId);
            CHECK(kind == "base");
        }
        if (kind == "base") withBase.insert(id);
        previousId = id;
        previousKind = kindIndex;
    }
    for (const std::string& id : ids) {
        INFO("material: " << id);
        CHECK(withBase.contains(id));
    }
}

TEST_CASE("UTA-0275: a texture's DetailTexture bakes as a BC4 grey picture at its own size - with its mips",
          "[ubake][bake]") {
    // An 8x8 detail, grey 40 on its left half and 200 on its right, under a
    // 4x4 surface texture: its own size, not the surface's.
    MapBuilder map;
    Picture grain{8, 8, {}, {{40, 40, 40, 255}, {200, 200, 200, 255}}};
    for (std::uint32_t texel = 0; texel < 64; ++texel) grain.indices.push_back(texel % 8 < 4 ? 0 : 1);
    const std::int32_t detail = map.addTexture(TextureSpec{"Grain", "", grain, false});
    TextureSpec wall{"Wall", "", picture(6), false};
    wall.detailTexture = detail;
    map.addSurface(map.addTexture(wall));
    map.addSurface(map.addTexture(TextureSpec{"Floor", "", picture(7), false}));

    JobSystem jobs(2);
    const BakeResult result = baked(map.build(), NOTHING_AVAILABLE, jobs);
    REQUIRE(result.bundle.textures.has_value());
    const auto& textures = *result.bundle.textures;
    const auto found = std::ranges::find(textures, std::string("dm-fixture.wall:detail"),
                                         &uta::ubundle::CompressedTexture::name);
    REQUIRE(found != textures.end());
    CHECK(found->format == uta::ubundle::BlockFormat::BC4);
    CHECK(found->width == 8);
    CHECK(found->height == 8);
    CHECK(found->mipCount == 4);
    // The base level's two blocks, left then right: every texel 40, then 200.
    REQUIRE(found->blocks.size() >= 16);
    for (int block = 0; block < 2; ++block) {
        const std::size_t at = static_cast<std::size_t>(block) * 8;
        const int e0 = int(found->blocks[at]), e1 = int(found->blocks[at + 1]);
        std::uint64_t bits = 0;
        for (int i = 0; i < 6; ++i) bits |= std::uint64_t(found->blocks[at + 2 + i]) << (8 * i);
        for (int t = 0; t < 16; ++t) {
            const int index = int((bits >> (3 * t)) & 7);
            int value = 0;
            if (index == 0) value = e0;
            else if (index == 1) value = e1;
            else if (e0 > e1) value = ((8 - index) * e0 + (index - 1) * e1) / 7;
            else if (index < 6) value = ((6 - index) * e0 + (index - 1) * e1) / 5;
            else value = index == 6 ? 0 : 255;
            INFO("block " << block << " texel " << t);
            CHECK(std::abs(value - (block == 0 ? 40 : 200)) <= 1);
        }
    }
    // A texture naming no detail bakes none.
    CHECK(std::ranges::find(textures, std::string("dm-fixture.floor:detail"),
                            &uta::ubundle::CompressedTexture::name)
          == textures.end());
}

TEST_CASE("UTA-0664: of a texture's two Palette properties the last one decides", "[ubake][bake]") {
    // UT99 loads a property list in order, each tag over the one before, so
    // the last Palette is the texture's. A one-colour detail: grey 40 under
    // its first palette, 200 under its last.
    MapBuilder map;
    TextureSpec grain{"Grain", "", Picture{4, 4, std::vector<std::uint8_t>(16, 0), {{40, 40, 40, 255}}}, false};
    grain.lastPalette = {{200, 200, 200, 255}};
    TextureSpec wall{"Wall", "", picture(6), false};
    wall.detailTexture = map.addTexture(grain);
    map.addSurface(map.addTexture(wall));

    JobSystem jobs(2);
    const BakeResult result = baked(map.build(), NOTHING_AVAILABLE, jobs);
    REQUIRE(result.bundle.textures.has_value());
    const auto& textures = *result.bundle.textures;
    const auto found = std::ranges::find(textures, std::string("dm-fixture.wall:detail"),
                                         &uta::ubundle::CompressedTexture::name);
    REQUIRE(found != textures.end());
    REQUIRE(found->blocks.size() >= 8);
    // A flat BC4 block: both end points are its one grey.
    CHECK(std::abs(int(found->blocks[0]) - 200) <= 1);
    CHECK(std::abs(int(found->blocks[1]) - 200) <= 1);
}

TEST_CASE("every GEOM material is a MATS id and a skipped texture's surface wears none",
          "[ubake][geom]") {
    // UTA-0109 INV-10. The standard fixture's four surfaces each make a
    // material; a fifth names a texture carrying a Format property, which is
    // skipped (UTA-0011 INV-9), so its surface must draw wearing nothing.
    Fixture fixture = standardFixture();
    const std::int32_t odd = fixture.map.addTexture(TextureSpec{"Odd", "", picture(4), true});
    fixture.map.addSurface(odd);
    MemoryPackages packages = memoryPackagesFor(fixture);
    JobSystem jobs(2);
    const BakeResult result = baked(fixture.map.build(), packages.resolver(), jobs);

    REQUIRE(result.skipped.size() == 1);
    const std::vector<std::string> ids = idsOf(result);
    const std::set<std::string> known(ids.begin(), ids.end());
    REQUIRE(result.bundle.geometry.has_value());

    std::size_t wearingNothing = 0;
    std::uint64_t indices = 0;
    for (const auto& batch : result.bundle.geometry->batches) {
        indices += batch.indexCount;
        if (batch.material.empty()) {
            ++wearingNothing;
            continue;
        }
        INFO("batch material " << batch.material);
        CHECK(known.count(batch.material) == 1);
    }
    CHECK(wearingNothing == 1);
    CHECK(indices == 5 * 6); // every surface drew its square: two triangles each
}

TEST_CASE("a texture's DrawScale sets how far one repeat of it spans", "[ubake][geom]") {
    // UTA-0109 INV-11. The floor texture is four texels wide and its square 64
    // units, so the far corner lands at u = 64 / (4 * scale). A DrawScale that
    // is not a finite positive number counts as 1.
    const auto farU = [](float drawScale, float then = 0) {
        Fixture fixture;
        TextureSpec floor{"Floor", "", picture(2), false};
        floor.drawScale = drawScale;
        floor.drawScaleThen = then;
        fixture.map.addSurface(fixture.map.addTexture(floor));
        MemoryPackages packages = memoryPackagesFor(fixture);
        JobSystem jobs(1);
        const BakeResult result = baked(fixture.map.build(), packages.resolver(), jobs);
        REQUIRE(result.bundle.geometry.has_value());
        REQUIRE_FALSE(result.bundle.geometry->vertices.empty());
        float most = 0;
        for (const auto& vertex : result.bundle.geometry->vertices) most = std::max(most, vertex.u);
        return most;
    };
    CHECK(farU(0) == 16.0F); // no DrawScale property at all
    CHECK(farU(2) == 8.0F);
    CHECK(farU(-1) == 16.0F);
    CHECK(farU(std::numeric_limits<float>::quiet_NaN()) == 16.0F);
    CHECK(farU(4, 2) == 8.0F); // UTA-0719: the last of two, as the engine keeps
    CHECK(farU(1e-38F) == 16.0F * 1024); // and no scale so small that a place overflows
}

TEST_CASE("UTA-0277 INV-9: tileQuestions lists every Unsure material once with most surfaces first",
          "[ubake][bake][tilekind]") {
    const Fixture fixture = standardFixture();
    MemoryPackages packages = memoryPackagesFor(fixture);
    const std::vector<std::uint8_t> bytes = fixture.map.build();
    const auto map = Package::open(uta::test::asBytes(bytes));
    REQUIRE(map.has_value());
    // Limits no score reaches either way, so every judged material is Unsure;
    // the masked variant and the mover's are excluded and stay Fixed.
    const uta::ubake::TileLimits unsure{0, std::numeric_limits<double>::infinity(), 0,
                                        std::numeric_limits<double>::infinity()};
    JobSystem jobs(2);
    const auto result = detail::bake(*map, MAP_NAME, packages.resolver(), jobs, &uta::umat::curated,
                                     uta::umat::TEXTURE_BUDGET_BYTES, nullptr, uta::umat::isFlame, nullptr, unsure);
    REQUIRE(result.has_value());
    REQUIRE(result->bundle.materials.has_value());
    REQUIRE(result->bundle.geometry.has_value());

    std::set<std::string> unsureIds;
    std::size_t fixed = 0;
    for (const uta::ubundle::MaterialRecord& record : *result->bundle.materials) {
        if (record.tileKind == uta::ubundle::TileKind::Unsure) unsureIds.insert(record.id);
        if (record.tileKind == uta::ubundle::TileKind::Fixed) ++fixed;
    }
    REQUIRE_FALSE(unsureIds.empty());
    REQUIRE(fixed > 0); // so a Fixed material listed would show

    std::set<std::string> listed;
    for (std::size_t i = 0; i < result->tileQuestions.size(); ++i) {
        const uta::ubake::TileQuestion& question = result->tileQuestions[i];
        INFO(question.material);
        CHECK(listed.insert(question.material).second); // once
        CHECK(question.hash.size() == 64);
        CHECK(question.surfaces > 0);
        const auto& n = question.normal;
        CHECK(std::abs(n[0] * n[0] + n[1] * n[1] + n[2] * n[2] - 1.0) < 1e-9);
        // UTA-0294: the furthest step the drawn surfaces leave clear.
        const uta::ubake::SurfaceRays rays(*result->bundle.geometry);
        const uta::ubake::Vec3 at{question.at[0], question.at[1], question.at[2]};
        const uta::ubake::Vec3 normal{n[0], n[1], n[2]};
        const std::array<double, 5> steps{32, 64, 96, 128, 192};
        const auto step = std::ranges::find(steps, question.clear);
        REQUIRE(step != steps.end());
        if (step != steps.begin()) CHECK_FALSE(rays.blocked(at + normal, at + normal * question.clear));
        if (std::next(step) != steps.end()) CHECK(rays.blocked(at + normal, at + normal * *std::next(step)));
        if (i > 0) CHECK(result->tileQuestions[i - 1].surfaces >= question.surfaces);
    }
    CHECK(listed == unsureIds);

    // At the shipped limits the same bake lists exactly its Unsure materials.
    const auto shipped = detail::bake(*map, MAP_NAME, packages.resolver(), jobs, &uta::umat::curated,
                                      uta::umat::TEXTURE_BUDGET_BYTES);
    REQUIRE(shipped.has_value());
    REQUIRE(shipped->bundle.materials.has_value());
    std::set<std::string> shippedUnsure, shippedListed;
    for (const uta::ubundle::MaterialRecord& record : *shipped->bundle.materials)
        if (record.tileKind == uta::ubundle::TileKind::Unsure) shippedUnsure.insert(record.id);
    for (const uta::ubake::TileQuestion& question : shipped->tileQuestions) shippedListed.insert(question.material);
    CHECK(shippedListed == shippedUnsure);
}

TEST_CASE("UTA-0181 INV-1: a replacement enters the bake name", "[ubake][name][replacement]") {
    const TempDir dir;
    const fs::path map = writeInstall(dir.path() / "install", standardFixture());
    auto install = Install::open(dir.path() / "install");
    REQUIRE(install.has_value());
    const fs::path folder = dir.path() / "replacements";
    const auto nameWith = [&](const fs::path& replacements) {
        const auto name = uta::ubake::bakeName(map, *install, nullptr, replacements);
        if (!name.has_value()) FAIL("no name: " << name.error().message());
        return *name;
    };
    const auto write = [](const fs::path& file, std::uint8_t value) {
        fs::create_directories(file.parent_path());
        REQUIRE(uta::fs::writeFileAtomically(file, std::vector<std::byte>(8, std::byte{value})).has_value());
    };

    const std::string none = nameWith({});
    fs::create_directories(folder);
    CHECK(nameWith(folder) == none); // an empty folder is no folder

    // A package outside the closure is not counted.
    write(folder / "OtherPkg" / "floor.png", 1);
    CHECK(nameWith(folder) == none);
    // Nor is a file that is not a .png.
    write(folder / "dm-fixture" / "floor.txt", 1);
    CHECK(nameWith(folder) == none);

    // The map's own package, matched folded, is.
    write(folder / "DM-Fixture" / "floor.png", 1);
    const std::string own = nameWith(folder);
    CHECK(own != none);
    write(folder / "DM-Fixture" / "floor.png", 2); // one byte changed
    CHECK(nameWith(folder) != own);
    // So is a closure package's.
    const std::string before = nameWith(folder);
    write(folder / "texpkg" / "metal.plate.png", 1);
    CHECK(nameWith(folder) != before);
}

TEST_CASE("UTA-0181 INV-1: replacements enter the byte string counted - after the recipe", "[ubake][name][replacement]") {
    std::array<std::byte, 32> mapDigest{};
    std::array<std::byte, 32> pictureDigest{};
    mapDigest.fill(std::byte{0x11});
    pictureDigest.fill(std::byte{0x44});

    NameInputs inputs;
    inputs.bakerVersion = "r1-f3-l0123456789abcdef";
    inputs.mapName = "dm-x";
    inputs.mapDigest = mapDigest;
    inputs.replacements = {{"dm-x", "floor", "unused", pictureDigest}, {"tex", "a.b", "unused", std::nullopt}};

    std::string expected = "uta-bake-name-2\n";
    expected += "r1-f3-l0123456789abcdef\n";
    expected += '\0'; // no recipe
    expected += std::string("\x02\0\0\0", 4);
    expected += "dm-x/floor\n";
    expected += '\x01';
    for (const std::byte part : pictureDigest) expected += static_cast<char>(part);
    expected += "tex/a.b\n";
    expected += '\0'; // unreadable
    expected += "dm-x\n";
    for (const std::byte part : mapDigest) expected += static_cast<char>(part);

    const auto digest = uta::sha256(std::as_bytes(std::span<const char>(expected.data(), expected.size())));
    CHECK(detail::bakeNameOf(inputs) == hexOf(digest));
}

TEST_CASE("UTA-0701: a source or a detail texture carrying a Format property is not read", "[ubake][bake]") {
    for (const bool format : {false, true}) {
        INFO("Format property: " << format);
        MapBuilder map;
        const std::int32_t other = map.addTexture(TextureSpec{"Other", "", picture(4), format});
        TextureSpec goo{"Goo", "", picture(8), false};
        goo.className = "WetTexture";
        goo.emptyLevel = true;
        goo.sourceTexture = other;
        TextureSpec wall{"Wall", "", picture(6), false};
        wall.detailTexture = other;
        map.addSurface(map.addTexture(goo));
        map.addSurface(map.addTexture(wall));
        JobSystem jobs(2);
        const BakeResult result = baked(map.build(), NOTHING_AVAILABLE, jobs);
        const std::vector<std::string> ids = idsOf(result);
        CHECK(std::ranges::count(ids, "dm-fixture.goo") == (format ? 0 : 1));
        CHECK(std::ranges::count(ids, "dm-fixture.wall") == 1);
        REQUIRE(result.bundle.textures.has_value());
        CHECK(std::ranges::count(*result.bundle.textures, std::string("dm-fixture.wall:detail"),
                                 &uta::ubundle::CompressedTexture::name)
              == (format ? 0 : 1));
        if (!format) continue;
        REQUIRE(result.skipped.size() == 1);
        CHECK(result.skipped[0].material == "dm-fixture.goo");
        CHECK(result.skipped[0].reason.find("Format") != std::string::npos);
    }
}
