// UTA-0273: see-through water -- docs/specs/UTA-0273-see-through-water.md
// SS 4, INV-1 to INV-5.
//
// THE SCENES STAND ON END. The camera looks along +X, as the fixture's squares
// face it, so the "floor" is a square further along +X than the water, and
// the water's depth is the gap between the two planes.
//
// EVERYTHING IS UNLIT, and there are no probes and no sky: the water's
// reflection is black, so a pixel is the water's picture and what is behind it.
//
// EACH FRAME IS A FRESH RENDERER'S FIRST, as RenderWaterTest's are.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "device/DeviceFixture.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

using namespace uta::test::render;
using uta::ubundle::LiquidKind;
using uta::ubundle::LiquidLook;
using uta::urender::Camera;
using uta::urender::Config;
using uta::urender::Renderer;
using uta::urender::Tier;

namespace {

constexpr std::uint32_t SIZE = 128;
constexpr double PINNED = 1.0;
constexpr float WATER_AT = 64; // the water's plane, units from the eye
constexpr float WIDE = 4096;   // half a square that fills the view at every depth used here

/// A liquid look of `kind` with ripple `amplitude`, its ramp one colour, so a
/// Wave's colour does not change with its ripple.
LiquidLook look(LiquidKind kind, float amplitude) {
    LiquidLook look;
    look.kind = kind;
    look.amplitude = amplitude;
    look.frequency = 8;
    look.pan = {128, 128};
    look.size = {16, 16};
    for (auto& entry : look.ramp) entry = {0.1f, 0.1f, 0.1f};
    return look;
}

/// The colour frame of `bundle` from the default camera, from a fresh renderer
/// at `tier`; with `before`, that renderer first draws `before`.
std::vector<std::byte> frameOf(const uta::ubundle::Bundle& bundle, Tier tier,
                               const uta::ubundle::Bundle* before = nullptr) {
    Config config;
    config.width = SIZE;
    config.height = SIZE;
    config.linearOutput = true;
    config.tier = tier;
    config.hazeScale = 0;
    Renderer renderer = requireRenderer(config);
    renderer.pinLightSeconds(PINNED);
    if (before != nullptr) requireOk(renderer.draw(*before, Camera{}));
    requireOk(renderer.draw(bundle, Camera{}));
    auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    return std::move(*pixels);
}

Rgba centreOf(const std::vector<std::byte>& frame) { return pixelAt(frame, SIZE, SIZE / 2, SIZE / 2); }

/// The largest difference between `a` and `b` in any colour channel.
int channelGap(const Rgba& a, const Rgba& b) {
    return std::max({std::abs(int(a.r) - int(b.r)), std::abs(int(a.g) - int(b.g)), std::abs(int(a.b) - int(b.b))});
}

/// The water: a translucent, unlit square of material "pool" at WATER_AT, filling the view.
void addWater(uta::ubundle::Geometry& geometry) {
    addSquare(geometry, WATER_AT, 0, 0, WIDE, "pool", PF_TRANSLUCENT | PF_UNLIT);
}

/// Material "pool": a solid `picture` with `liquid`.
void addPool(uta::ubundle::Bundle& bundle, const Rgba& picture, const LiquidLook& liquid) {
    addSolidMaterial(bundle, "pool", picture);
    bundle.materials->back().liquid = liquid;
}

// -- INV-1 and INV-2: a light floor `depth` units behind dark, still water ----

uta::ubundle::Bundle poolOver(float depth) {
    uta::ubundle::Geometry geometry;
    addSquare(geometry, WATER_AT + depth, 0, 0, WIDE, "floor", PF_UNLIT);
    addWater(geometry);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "floor", Rgba{201, 201, 201, 255});
    addPool(bundle, Rgba{21, 21, 21, 255}, look(LiquidKind::Wet, 0));
    return bundle;
}

// -- INV-3: a floor sloping through the water's plane -------------------------

/// A floor that runs through the water's plane at a slope of a half: one side
/// of the view it stands in front of the water, the other side behind. With
/// `water`, white still water.
uta::ubundle::Bundle shore(bool water) {
    uta::ubundle::Geometry geometry;
    addSquare(geometry, WATER_AT, 0, 0, WIDE, "floor", PF_UNLIT);
    for (std::size_t i = geometry.vertices.size() - 4; i < geometry.vertices.size(); ++i) {
        auto& p = geometry.vertices[i].position;
        p[0] = WATER_AT + p[2] / 2; // deeper as the view goes up
    }
    if (water) addWater(geometry);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "floor", Rgba{101, 101, 101, 255});
    if (water) addPool(bundle, Rgba{255, 255, 255, 255}, look(LiquidKind::Wet, 0));
    return bundle;
}

// -- INV-4: a checker floor behind a Wave ------------------------------------

constexpr float CELL = 4; // half a checker square, units

uta::ubundle::Bundle waveOverChecker(float amplitude) {
    uta::ubundle::Geometry geometry;
    for (int j = -16; j < 16; ++j)
        for (int i = -16; i < 16; ++i)
            addSquare(geometry, WATER_AT + 64, float(2 * i + 1) * CELL * 2, float(2 * j + 1) * CELL * 2, CELL * 2,
                      ((i + j) & 1) != 0 ? "white" : "black", PF_UNLIT);
    addWater(geometry);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "white", Rgba{255, 255, 255, 255});
    addSolidMaterial(bundle, "black", Rgba{1, 1, 1, 255});
    addPool(bundle, Rgba{1, 1, 1, 255}, look(LiquidKind::Wave, amplitude));
    return bundle;
}

/// How many pixels of `a` and `b` differ by more than 8 levels in some channel.
int changedPixels(const std::vector<std::byte>& a, const std::vector<std::byte>& b) {
    int changed = 0;
    for (std::uint32_t y = 0; y < SIZE; ++y)
        for (std::uint32_t x = 0; x < SIZE; ++x)
            if (channelGap(pixelAt(a, SIZE, x, y), pixelAt(b, SIZE, x, y)) > 8) ++changed;
    return changed;
}

// -- INV-5: a red pillar in front of the water --------------------------------

constexpr float PILLAR_AT = WATER_AT / 2;
constexpr float PILLAR_HALF = 6;

/// A blue floor behind a strongly rippling Wave and, with `pillar`, a red
/// square nearer than the water, at the centre of the view.
uta::ubundle::Bundle pillarBeforePool(bool pillar) {
    uta::ubundle::Geometry geometry;
    addSquare(geometry, WATER_AT + 64, 0, 0, WIDE, "floor", PF_UNLIT);
    if (pillar) addSquare(geometry, PILLAR_AT, 0, 0, PILLAR_HALF, "pillar", PF_UNLIT);
    addWater(geometry);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "floor", Rgba{1, 1, 255, 255});
    if (pillar) addSolidMaterial(bundle, "pillar", Rgba{255, 1, 1, 255});
    addPool(bundle, Rgba{1, 1, 1, 255}, look(LiquidKind::Wave, 128));
    return bundle;
}

// -- INV-6: a small far pool, after a pool filling the view -------------------

// Near enough that the ripple bends what is behind by several pixels, far
// enough that what the water can read is about half the frame.
constexpr float FAR_POOL_AT = 128;
constexpr float FAR_POOL_HALF = 8; // four pixels of the half-view either side

/// A `floor` floor behind a strongly rippling Wave filling the view. Drawn
/// first, it leaves its floor in the whole of the scene copy.
uta::ubundle::Bundle poolFilling(const Rgba& floor) {
    uta::ubundle::Geometry geometry;
    addSquare(geometry, WATER_AT + 64, 0, 0, WIDE, "floor", PF_UNLIT);
    addWater(geometry);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "floor", floor);
    addPool(bundle, Rgba{1, 1, 1, 255}, look(LiquidKind::Wave, 128));
    return bundle;
}

/// A small, strongly rippling Wave, over a checker floor whose cells are a
/// few pixels, so a bend shows; `swapped` swaps its two colours.
uta::ubundle::Bundle farPool(bool swapped = false) {
    uta::ubundle::Geometry geometry;
    for (int j = -16; j < 16; ++j)
        for (int i = -16; i < 16; ++i)
            addSquare(geometry, FAR_POOL_AT + 64, float(2 * i + 1) * CELL, float(2 * j + 1) * CELL, CELL,
                      (((i + j) & 1) != 0) != swapped ? "white" : "black", PF_UNLIT);
    addSquare(geometry, FAR_POOL_AT, 0, 0, FAR_POOL_HALF, "pool", PF_TRANSLUCENT | PF_UNLIT);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "white", Rgba{255, 255, 255, 255});
    addSolidMaterial(bundle, "black", Rgba{1, 1, 1, 255});
    addPool(bundle, Rgba{1, 1, 1, 255}, look(LiquidKind::Wave, 128));
    return bundle;
}

} // namespace

TEST_CASE("UTA-0273 INV-1: below Ultra water does not show its depth", "[device][refraction]") {
    removeDisplay();
    const Rgba shallow = centreOf(frameOf(poolOver(16), Tier::High));
    const Rgba deep = centreOf(frameOf(poolOver(256), Tier::High));
    CAPTURE(shallow, deep);
    CHECK(shallow == deep);
}

TEST_CASE("UTA-0273 INV-2: deeper water is darker and red goes first", "[device][refraction]") {
    removeDisplay();
    const Rgba shallow = centreOf(frameOf(poolOver(16), Tier::Ultra));
    const Rgba deep = centreOf(frameOf(poolOver(256), Tier::Ultra));
    CAPTURE(shallow, deep);
    CHECK(deep.r < shallow.r);
    CHECK(deep.g < shallow.g);
    CHECK(deep.b < shallow.b);
    CHECK(int(shallow.r) - int(deep.r) > int(shallow.b) - int(deep.b));
}

TEST_CASE("UTA-0273 INV-3: the shore is soft", "[device][refraction]") {
    removeDisplay();
    // At High the white water covers the floor wherever the floor lies behind
    // it, so in each column the first such pixel is the water's edge.
    const std::vector<std::byte> high = frameOf(shore(true), Tier::High);
    const std::vector<std::byte> ultra = frameOf(shore(true), Tier::Ultra);
    const std::vector<std::byte> dry = frameOf(shore(false), Tier::Ultra);
    const auto wet = [&](std::uint32_t x, std::uint32_t y) {
        return channelGap(pixelAt(high, SIZE, x, y), pixelAt(dry, SIZE, x, y)) > 32;
    };
    int edges = 0;
    for (std::uint32_t x = SIZE / 4; x < SIZE * 3 / 4; ++x)
        for (std::uint32_t y = 1; y < SIZE; ++y) {
            if (wet(x, y) == wet(x, y - 1)) continue;
            const std::uint32_t inside = wet(x, y) ? y : y - 1;
            const Rgba seen = pixelAt(ultra, SIZE, x, inside);
            const Rgba floor = pixelAt(dry, SIZE, x, inside);
            CAPTURE(x, inside, seen, floor);
            CHECK(channelGap(seen, floor) <= 4);
            ++edges;
            break;
        }
    CHECK(edges == int(SIZE / 2)); // every column read found its edge
}

TEST_CASE("UTA-0273 INV-4: a ripple bends what is behind", "[device][refraction]") {
    removeDisplay();
    const int ultra =
        changedPixels(frameOf(waveOverChecker(128), Tier::Ultra), frameOf(waveOverChecker(0), Tier::Ultra));
    const int high = changedPixels(frameOf(waveOverChecker(128), Tier::High), frameOf(waveOverChecker(0), Tier::High));
    CAPTURE(ultra, high);
    CHECK(ultra > high + int(SIZE)); // more than a row's worth more
}

TEST_CASE("UTA-0273 INV-5: nothing in front of the water shows through it", "[device][refraction]") {
    removeDisplay();
    const std::vector<std::byte> with = frameOf(pillarBeforePool(true), Tier::Ultra);
    const std::vector<std::byte> without = frameOf(pillarBeforePool(false), Tier::Ultra);
    // The pillar spans PILLAR_HALF / PILLAR_AT of the half-view either side of
    // the centre (a 90-degree view); its edges' neighbours are within 16 pixels.
    // It is told by where it is, a pixel of edge allowed, and never by its
    // colour: red showing through the water is the fault looked for.
    const int half = int(float(SIZE) / 2 * PILLAR_HALF / PILLAR_AT);
    int pillarPixels = 0, beside = 0;
    for (std::uint32_t y = 0; y < SIZE; ++y)
        for (std::uint32_t x = 0; x < SIZE; ++x) {
            const Rgba p = pixelAt(with, SIZE, x, y);
            const int dx = std::abs(int(x) - int(SIZE / 2)), dy = std::abs(int(y) - int(SIZE / 2));
            const int out = std::max(dx, dy);
            if (out < half && p.r > 128 && p.b < 64) ++pillarPixels;
            if (out <= half + 1 || out > half + 16) continue;
            ++beside;
            const Rgba bare = pixelAt(without, SIZE, x, y);
            CAPTURE(x, y, p, bare);
            CHECK(int(p.r) <= int(bare.r) + 4);
        }
    CHECK(pillarPixels > 2 * half * half); // the pillar is there, most of it at least
    CHECK(beside > 0);
}

TEST_CASE("UTA-0273 INV-6: water reads only what this frame copied", "[device][refraction]") {
    removeDisplay();
    // UTA-0448 copies only the part of the frame the water can read. Outside
    // it the copy still holds the frame before's floor, red in one run and
    // blue in the other, so a read past it differs between the two.
    const uta::ubundle::Bundle pool = farPool();
    const uta::ubundle::Bundle red = poolFilling(Rgba{255, 1, 1, 255});
    const uta::ubundle::Bundle blue = poolFilling(Rgba{1, 1, 255, 255});
    const std::vector<std::byte> afterRed = frameOf(pool, Tier::Ultra, &red);
    const std::vector<std::byte> afterBlue = frameOf(pool, Tier::Ultra, &blue);
    CHECK(changedPixels(afterRed, afterBlue) == 0);
    CHECK(afterRed == afterBlue);

    // The control: the water reads this frame's copy at all. With the checker
    // behind it swapped, the pool's own pixels change; water that read nothing
    // would agree with itself above just as well.
    const std::vector<std::byte> swapped = frameOf(farPool(true), Tier::Ultra, &red);
    int poolPixels = 0, poolChanged = 0;
    for (std::uint32_t y = SIZE / 2 - 3; y < SIZE / 2 + 3; ++y)
        for (std::uint32_t x = SIZE / 2 - 3; x < SIZE / 2 + 3; ++x) {
            ++poolPixels;
            if (channelGap(pixelAt(afterRed, SIZE, x, y), pixelAt(swapped, SIZE, x, y)) > 8) ++poolChanged;
        }
    CAPTURE(poolPixels, poolChanged);
    CHECK(poolChanged * 2 > poolPixels);
}
