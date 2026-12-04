// The materials' staging buffer -- review-code 2026-10-15 (UTA-0365).
// vkCmdCopyBufferToImage needs each bufferOffset to be a multiple of the
// format's block size, 16 bytes for BC5 and BC7. A BC4 map with a full mip
// chain is 8 bytes past a multiple of 16, so a plain running total started
// the next BC7 map misaligned.

#include "urender/Materials.h"

#include "core/Jobs.h"
#include "ubundle/Bundle.h"
#include "umat/Derive.h"
#include "umat/Material.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

TEST_CASE("UTA-0365: every texture starts its staging run on a 16-byte boundary", "[urender][materials]") {
    // A BC4 4x4 map with its 2x2 and 1x1 levels is three 8-byte blocks, then
    // a BC7 map, then an RGBA8 fire picture of 3x1 texels, then one more.
    const std::vector<std::size_t> sizes{24, 16, 12, 16};
    const uta::urender::StagingLayout layout = uta::urender::stagingLayout(sizes);
    REQUIRE(layout.starts.size() == sizes.size());
    CHECK(layout.starts == std::vector<VkDeviceSize>{0, 32, 48, 64});
    CHECK(layout.total == 80);
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        CAPTURE(i);
        CHECK(layout.starts[i] % 16 == 0);
        if (i + 1 < sizes.size()) CHECK(layout.starts[i] + sizes[i] <= layout.starts[i + 1]);
    }
}

// UTA-0451: which materials draw with highlights. A roughness map at umat's
// default must read as plain and a shinier one as glossy, from the encoder's
// own blocks, so the cut is tested on what a bake writes.
namespace {

uta::ubundle::CompressedTexture roughMap(std::uint8_t baseRoughness) {
    // A height ramp over every value, so the map spans baseRoughness's whole
    // range under umat::roughnessOf.
    uta::umat::Image height{.width = 16, .height = 16, .channels = 1, .pixels = {}};
    for (std::uint32_t i = 0; i < 256; ++i) height.pixels.push_back(static_cast<std::byte>(i));
    const uta::umat::Image rough = uta::umat::roughnessOf(height, baseRoughness);
    uta::JobSystem jobs(1);
    auto compressed = uta::umat::compress("t:rough", std::span<const uta::umat::Image>(&rough, 1),
                                          uta::ubundle::BlockFormat::BC4, 16, 16, jobs);
    REQUIRE(compressed.has_value());
    return *std::move(compressed);
}

} // namespace

TEST_CASE("UTA-0451: a roughness map at umat's default reads as plain - near its true floor",
          "[urender][materials]") {
    // roughnessOf: 191 + (128 - h) / 4 over h in 0..255 reaches 159 at its lowest.
    // The encoder moves a value by a few, so the floor sits near 159, not on it.
    const int floor = uta::urender::bc4Floor(roughMap(191));
    CHECK(floor >= int{uta::urender::GLOSSY_BELOW});
    CHECK(floor <= 159 + 4);
}

TEST_CASE("UTA-0451: a shinier roughness map reads as glossy", "[urender][materials]") {
    // 120 + (128 - h) / 4 reaches 88 at its lowest and 152 at its highest.
    const int floor = uta::urender::bc4Floor(roughMap(120));
    CHECK(floor < int{uta::urender::GLOSSY_BELOW});
    CHECK(floor <= 88 + 4);
}

TEST_CASE("UTA-0451: a BC4 block that decodes a texel to 0 has floor 0", "[urender][materials]") {
    // red0 <= red1 selects the six-value mode, where index 6 is 0. Texel 0
    // takes it; the endpoints alone would say 200.
    uta::ubundle::CompressedTexture texture{.name = "t:rough", .format = uta::ubundle::BlockFormat::BC4,
                                            .width = 4, .height = 4, .sourceWidth = 4, .sourceHeight = 4,
                                            .mipCount = 1, .blocks = {}};
    for (const unsigned value : {200u, 220u, 6u, 0u, 0u, 0u, 0u, 0u})
        texture.blocks.push_back(static_cast<std::byte>(value));
    CHECK(uta::urender::bc4Floor(texture) == 0);
    texture.blocks[2] = std::byte{0}; // every texel index 0: red0
    CHECK(uta::urender::bc4Floor(texture) == 200);
}

TEST_CASE("UTA-0451: a texture bc4Floor cannot read counts as glossy", "[urender][materials]") {
    uta::ubundle::CompressedTexture texture = roughMap(191);
    texture.format = uta::ubundle::BlockFormat::BC7;
    CHECK(uta::urender::bc4Floor(texture) == 0);
    texture = roughMap(191);
    texture.blocks.resize(8);
    CHECK(uta::urender::bc4Floor(texture) == 0);
}

namespace {

/// One triangle of `material`, its corners at these (u, v), as a geometry of
/// its own batch.
void addTriangle(uta::ubundle::Geometry& geometry, const std::string& material,
                 std::array<std::array<float, 2>, 3> corners) {
    const auto first = static_cast<std::uint32_t>(geometry.indices.size());
    for (const auto& [u, v] : corners) {
        geometry.indices.push_back(static_cast<std::uint32_t>(geometry.vertices.size()));
        geometry.vertices.push_back({.u = u, .v = v});
    }
    geometry.batches.push_back({.material = material, .firstIndex = first, .indexCount = 3});
}

} // namespace

TEST_CASE("UTA-0315: a material is widely repeated where one triangle spans two repeats both ways",
          "[urender][materials]") {
    uta::ubundle::Geometry level;
    addTriangle(level, "floor", {{{0, 0}, {2, 0}, {0, 2}}});      // exactly two each way: counts
    addTriangle(level, "sign", {{{0, 0}, {1, 0}, {0, 1}}});       // one repeat, drawn once
    addTriangle(level, "trim", {{{0, 0}, {12, 0}, {0, 0.5F}}});   // a corridor's run: one way only
    addTriangle(level, "tall", {{{0, 0}, {0.5F, 0}, {0, 12}}});   // the other way only
    addTriangle(level, "almost", {{{0, 0}, {1.99F, 0}, {0, 3}}}); // short of two along u
    uta::ubundle::Geometry lift;
    addTriangle(lift, "liftfloor", {{{-1, -1}, {1.5F, -1}, {-1, 1.5F}}});
    uta::ubundle::Bundle bundle;
    bundle.geometry = std::move(level);
    bundle.movers = std::vector<uta::ubundle::MoverShape>{{.geometry = std::move(lift)}};

    const auto wide = uta::urender::widelyRepeated(bundle);
    CHECK(wide == std::unordered_set<std::string>{"floor", "liftfloor"});
}

TEST_CASE("UTA-0315: one wide triangle among narrow ones marks its material", "[urender][materials]") {
    uta::ubundle::Geometry level;
    addTriangle(level, "wall", {{{0, 0}, {1, 0}, {0, 1}}});
    addTriangle(level, "wall", {{{5, 5}, {8, 5}, {5, 8}}});
    // The batch-per-triangle helper made two "wall" batches; one batch over
    // both triangles is the shape a bake writes.
    level.batches = {{.material = "wall", .firstIndex = 0, .indexCount = 6}};
    uta::ubundle::Bundle bundle;
    bundle.geometry = std::move(level);
    CHECK(uta::urender::widelyRepeated(bundle).contains("wall"));
}

TEST_CASE("UTA-0315: a Wet liquid's sheet is judged whole - however finely it is cut", "[urender][materials]") {
    // Four triangles a quarter of the sheet each: none spans two repeats, the
    // sheet does, as MH-()mG-TheBoat-V2mini-BP's sea is cut.
    const auto quarters = [](uta::ubundle::Geometry& geometry, const std::string& material, float size) {
        const auto first = static_cast<std::uint32_t>(geometry.indices.size());
        const float h = size / 2;
        for (const auto& [u, v] : std::array<std::array<float, 2>, 4>{{{0, 0}, {h, 0}, {0, h}, {h, h}}})
            addTriangle(geometry, material, {{{u, v}, {u + h, v}, {u, v + h}}});
        geometry.batches.erase(geometry.batches.end() - 4, geometry.batches.end());
        geometry.batches.push_back({.material = material, .firstIndex = first, .indexCount = 12});
    };
    uta::ubundle::Geometry level;
    quarters(level, "sea", 2.0F);   // Wet, two repeats each way in all
    quarters(level, "pool", 1.5F);  // Wet, short of two
    quarters(level, "tiles", 2.0F); // not a liquid: still judged triangle by triangle
    quarters(level, "lava", 2.0F);  // a Wave liquid: no picture of its own to flatten
    uta::ubundle::Bundle bundle;
    bundle.geometry = std::move(level);
    bundle.materials = std::vector<uta::ubundle::MaterialRecord>{
        {.id = "sea", .liquid = uta::ubundle::LiquidLook{.kind = uta::ubundle::LiquidKind::Wet}},
        {.id = "pool", .liquid = uta::ubundle::LiquidLook{.kind = uta::ubundle::LiquidKind::Wet}},
        {.id = "tiles"},
        {.id = "lava", .liquid = uta::ubundle::LiquidLook{.kind = uta::ubundle::LiquidKind::Wave}}};
    CHECK(uta::urender::widelyRepeated(bundle) == std::unordered_set<std::string>{"sea"});
}

// UTA-0545: no one allocation may pass the device's maxMemoryAllocationSize,
// which Vulkan only promises at 1 GiB -- the size of the tier's texture
// budget, before alignment.

TEST_CASE("UTA-0545: images start another block of their type where one would pass the allocation limit",
          "[urender][materials]") {
    using uta::urender::ImageNeed;
    // Under a 100-byte limit, type 0's first two images share a block (0 and
    // 48, ending at 88) and its third begins another; type 1 has its own.
    const std::vector<ImageNeed> images{{0, 40, 16}, {1, 40, 16}, {0, 40, 16}, {0, 40, 16}};
    const auto plan = uta::urender::planBlocks(images, 100);
    REQUIRE(plan.has_value());
    REQUIRE(plan->placements.size() == images.size());
    CHECK(plan->blocks.size() == 3);
    for (const auto& block : plan->blocks) CHECK(block.size <= 100);
    for (std::size_t i = 0; i < images.size(); ++i) {
        CAPTURE(i);
        const auto& at = plan->placements[i];
        REQUIRE(at.block < plan->blocks.size());
        CHECK(plan->blocks[at.block].type == images[i].type);
        CHECK(at.offset % images[i].alignment == 0);
        CHECK(at.offset + images[i].size <= plan->blocks[at.block].size);
        for (std::size_t j = 0; j < i; ++j)
            if (plan->placements[j].block == at.block) CHECK(plan->placements[j].offset + images[j].size <= at.offset);
    }
}

TEST_CASE("UTA-0545: an image larger than the allocation limit alone is refused", "[urender][materials]") {
    using uta::urender::ImageNeed;
    CHECK_FALSE(uta::urender::planBlocks(std::vector<ImageNeed>{{0, 101, 16}}, 100).has_value());
    CHECK(uta::urender::planBlocks(std::vector<ImageNeed>{{0, 100, 16}}, 100).has_value());
}

TEST_CASE("UTA-0545: staging is cut into runs that each stay within the allocation limit", "[urender][materials]") {
    using Runs = std::vector<std::pair<std::size_t, std::size_t>>;
    // Laid out whole: 0, 32, 48, 64 and 80, to 120.
    const std::vector<std::size_t> sizes{24, 16, 12, 16, 40};
    const auto runs = uta::urender::stagingRuns(sizes, 64);
    REQUIRE(runs.has_value());
    std::size_t next = 0;
    for (const auto& [first, end] : *runs) {
        CHECK(first == next);
        CHECK(end > first);
        const std::vector<std::size_t> part(sizes.begin() + static_cast<std::ptrdiff_t>(first),
                                            sizes.begin() + static_cast<std::ptrdiff_t>(end));
        CHECK(uta::urender::stagingLayout(part).total <= 64);
        next = end;
    }
    CHECK(next == sizes.size());
    CHECK(*runs == Runs{{0, 3}, {3, 5}});
    const auto whole = uta::urender::stagingRuns(sizes, 120);
    REQUIRE(whole.has_value());
    CHECK(*whole == Runs{{0, 5}});
}

TEST_CASE("UTA-0545: a texture larger than the allocation limit alone is refused for staging",
          "[urender][materials]") {
    CHECK_FALSE(uta::urender::stagingRuns({24, 65}, 64).has_value());
    CHECK(uta::urender::stagingRuns({24, 64}, 64).has_value());
}
