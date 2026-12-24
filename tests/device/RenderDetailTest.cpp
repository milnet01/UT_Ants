// UTA-0275: a texture's DetailTexture is multiplied into it near the camera,
// as twice its grey on displayed values, and fades out with distance.
//
// UTA-0054: and any picture of 64 texels or more wears a shared fine relief
// near the eye, from Medium up; the edges of a masked picture's holes are
// blended.
//
// The checks hold whatever DETAIL_FAR is fitted to: the weight falls linearly
// from the eye, so the near square, at 16 units, takes nearly all of it; the
// far one sits well past where the original shows any detail.
//
// EACH FRAME IS A FRESH RENDERER'S FIRST, as RenderLiquidsTest's are.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "device/DeviceFixture.h"

#include "urender/Device.h"
#include "urender/Materials.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace uta::test::render;
using uta::urender::Camera;
using uta::urender::Config;
using uta::urender::Renderer;
using uta::urender::Tier;

namespace {

constexpr std::uint32_t SIZE = 64;
constexpr float NEAR_DISTANCE = 16;
constexpr float FAR_DISTANCE = 8000;
const Rgba GREY{101, 101, 101, 255};

/// An unlit grey square filling the view at `distance`, wearing "wall"; with
/// `detail`, a one-level 4x4 BC4 detail of that grey throughout.
uta::ubundle::Bundle wall(float distance, std::optional<std::uint8_t> detail) {
    uta::ubundle::Geometry geometry;
    addSquare(geometry, distance, 0, 0, distance * 0.8f, "wall", PF_UNLIT);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "wall", GREY);
    if (detail) {
        uta::ubundle::CompressedTexture d;
        d.name = "wall:detail";
        d.format = uta::ubundle::BlockFormat::BC4;
        d.width = d.sourceWidth = 4;
        d.height = d.sourceHeight = 4;
        d.mipCount = 1;
        // Both endpoints the grey and every index 0: each texel is it exactly.
        d.blocks = {std::byte{*detail}, std::byte{*detail}, std::byte{0}, std::byte{0},
                    std::byte{0},       std::byte{0},       std::byte{0}, std::byte{0}};
        bundle.textures->push_back(std::move(d));
    }
    return bundle;
}

/// The centre pixel's red, from a fresh renderer's first frame.
int centre(const uta::ubundle::Bundle& bundle) {
    Config config;
    config.width = SIZE;
    config.height = SIZE;
    config.linearOutput = true;
    config.tier = Tier::Low;
    config.hazeScale = 0;
    Renderer renderer = requireRenderer(config);
    requireOk(renderer.draw(bundle, Camera{}));
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    return pixelAt(*pixels, SIZE, SIZE / 2, SIZE / 2).r;
}

} // namespace

TEST_CASE("UTA-0275: a mid-grey detail leaves a near surface as it was", "[device][detail]") {
    removeDisplay();
    const int plain = centre(wall(NEAR_DISTANCE, std::nullopt));
    INFO("plain " << plain);
    CHECK(std::abs(centre(wall(NEAR_DISTANCE, 128)) - plain) <= 1);
}

TEST_CASE("UTA-0275: a dark detail darkens and a bright one brightens a near surface", "[device][detail]") {
    removeDisplay();
    const int plain = centre(wall(NEAR_DISTANCE, std::nullopt));
    const int dark = centre(wall(NEAR_DISTANCE, 64));
    const int bright = centre(wall(NEAR_DISTANCE, 192));
    INFO("plain " << plain << " dark " << dark << " bright " << bright);
    CHECK(dark < plain - 10);
    CHECK(bright > plain + 10);
}

TEST_CASE("UTA-0275: a far surface shows no detail", "[device][detail]") {
    removeDisplay();
    const int plain = centre(wall(FAR_DISTANCE, std::nullopt));
    INFO("plain " << plain);
    CHECK(std::abs(centre(wall(FAR_DISTANCE, 64)) - plain) <= 1);
}

/// How much neighbouring pixels of a lit grey wall 16 units off differ, on
/// average over the middle of the image. Its picture is `texels` a side, all one
/// colour, so nothing but relief can make them differ much.
double grain(std::uint32_t texels, Tier tier) {
    uta::ubundle::Geometry geometry;
    addSquare(geometry, NEAR_DISTANCE, 0, 0, NEAR_DISTANCE * 0.8f, "wall", 0);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "wall", GREY);
    uta::ubundle::CompressedTexture& base = bundle.textures->back();
    base.width = base.height = base.sourceWidth = base.sourceHeight = texels;
    const std::vector<std::byte> block = base.blocks;
    base.blocks.clear();
    for (std::uint32_t i = 0; i < texels / 4 * (texels / 4); ++i)
        base.blocks.insert(base.blocks.end(), block.begin(), block.end());
    bundle.lights.emplace();
    bundle.lights->push_back(steadyLight({4, 14, 14}, 100, 10)); // across the wall, so a tilt shows

    Config config;
    config.width = SIZE;
    config.height = SIZE;
    config.linearOutput = true;
    config.tier = tier;
    config.hazeScale = 0;
    Renderer renderer = requireRenderer(config);
    requireOk(renderer.draw(bundle, Camera{}));
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    double sum = 0, light = 0;
    for (std::uint32_t y = 16; y < 48; ++y)
        for (std::uint32_t x = 16; x < 48; ++x) {
            const int here = pixelAt(*pixels, SIZE, x, y).r;
            sum += std::abs(here - pixelAt(*pixels, SIZE, x + 1, y).r);
            light += here;
        }
    INFO("mean " << light / 1024);
    REQUIRE(light / 1024 > 30);
    REQUIRE(light / 1024 < 220);
    return sum / 1024;
}

TEST_CASE("UTA-0054: a lit wall seen close up has fine relief from Medium up", "[device][detail]") {
    removeDisplay();
    const double smooth = grain(64, Tier::Low), rough = grain(64, Tier::Medium);
    INFO("Low " << smooth << " Medium " << rough);
    CHECK(rough > smooth + 1.5);
}

TEST_CASE("UTA-0054: a picture smaller than one repeat of the relief wears none", "[device][detail]") {
    removeDisplay();
    const double small = grain(4, Tier::Medium), plain = grain(4, Tier::Low);
    INFO("Medium " << small << " Low " << plain);
    CHECK(small < plain + 0.5);
}

/// A white masked and unlit square, its picture repeated `repeats` times, drawn
/// over black: the red of each pixel along the middle row, linear.
std::vector<int> cutOut(std::vector<std::byte> picture, float repeats, Tier tier) {
    uta::ubundle::Geometry geometry;
    // Off centre, so a hole's edge falls between pixel centres.
    addSquare(geometry, 100, 3.3f, 0, 60, "fence", PF_MASKED | PF_UNLIT);
    for (uta::ubundle::GeometryVertex& vertex : geometry.vertices) {
        vertex.u *= repeats;
        vertex.v *= repeats;
    }
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "fence", {255, 255, 255, 255});
    bundle.textures->back().blocks = std::move(picture);

    Config config;
    config.width = SIZE;
    config.height = SIZE;
    config.linearOutput = true;
    config.tier = tier;
    config.hazeScale = 0;
    Renderer renderer = requireRenderer(config);
    requireOk(renderer.draw(bundle, Camera{}));
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    std::vector<int> row;
    for (std::uint32_t x = 0; x < SIZE; ++x) row.push_back(pixelAt(*pixels, SIZE, x, SIZE / 2).r);
    return row;
}

/// How many of `row` are neither the black behind nor the white of the fence.
long between(const std::vector<int>& row) {
    return std::ranges::count_if(row, [](int red) { return red > 12 && red < 243; });
}

TEST_CASE("UTA-0054: the edge of a masked picture's hole is blended from Medium up", "[device][detail]") {
    removeDisplay();
    // The picture's right half is a hole.
    const std::vector<std::byte> bars = bc7TwoTone({255, 255, 255, 255}, {254, 254, 254, 0}, 0xCCCC);
    const std::vector<int> hard = cutOut(bars, 1, Tier::Low), soft = cutOut(bars, 1, Tier::Medium);
    CHECK(between(hard) == 0);
    CHECK(between(soft) >= 1);
    CHECK(between(soft) <= 4); // an edge or two, not a blur across the picture
    // What was solid still is.
    for (std::size_t x = 0; x < hard.size(); ++x)
        if (hard[x] >= 243) CHECK(soft[x] >= 243);
    // The square ends in the hole's own side. The picture repeats there, but
    // the square does not, so nothing of the next bar shows.
    const auto ends = [](const std::vector<int>& row) {
        const auto shown = [](int red) { return red > 12; };
        const auto first = std::ranges::find_if(row, shown);
        const auto last = std::ranges::find_if(row.rbegin(), row.rend(), shown).base();
        return last - first;
    };
    CHECK(ends(soft) <= ends(hard) + 2);
}

TEST_CASE("UTA-0054: a masked picture too small to see is a veil and no longer nothing", "[device][detail]") {
    removeDisplay();
    // Alpha under the threshold throughout, as a thin fence's smaller mips are.
    const std::vector<std::byte> thin = bc7Solid({255, 255, 255, 77});
    const int middle = SIZE / 2;
    CHECK(cutOut(thin, 64, Tier::Low)[middle] <= 12);
    const int veil = cutOut(thin, 64, Tier::Medium)[middle];
    CAPTURE(veil);
    CHECK(veil > 60);
    CHECK(veil < 200);
    // Seen large, the same alpha is a hole with no edge near.
    CHECK(cutOut(thin, 1, Tier::Medium)[middle] <= 12);
}

TEST_CASE("UTA-0545: a material whose only map is emit or glass or detail is a material of its own",
          "[device][detail]") {
    // Not the default material: that would leave its one map uploaded and
    // never drawn.
    removeDisplay();
    const auto gpu = requireGpu();
    for (const char* map : {"emit", "glass", "detail"}) {
        CAPTURE(map);
        uta::ubundle::Bundle bundle = bundleOf(uta::ubundle::Geometry{});
        bundle.materials.emplace().push_back({"lone", false});
        uta::ubundle::CompressedTexture texture;
        texture.name = std::string("lone:") + map;
        texture.format = uta::ubundle::BlockFormat::BC4;
        texture.width = texture.height = 4;
        texture.sourceWidth = texture.sourceHeight = 4;
        texture.mipCount = 1;
        texture.blocks = std::vector<std::byte>(8, std::byte{0});
        bundle.textures.emplace().push_back(std::move(texture));
        const auto set = uta::urender::MaterialSet::upload(*gpu, bundle, false);
        if (!set.has_value()) FAIL(set.error().message());
        CHECK(set->find("lone") != uta::urender::DEFAULT_MATERIAL);
    }
}
