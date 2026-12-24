// Shadow maps through the draw path -- docs/specs/UTA-0014-vulkan-draw-path.md
// SS 4.8 and SS 6.
//
// The planning is graded device-free (tests/unit/RenderShadowsTest.cpp). These
// cases grade what the pixels show: a surface behind an occluder goes dark
// while the rest of it stays lit, for two faces of a point light and for a
// spotlight; a still frame reuses its tiles and still shows the shadow; a
// room lit near one wall does not shadow itself (UTA-0182); and lights the
// atlas cannot hold are counted.
//
// EVERY SHADOW CASE HAS AN UNSHADOWED CONTROL PIXEL on the same square, so a
// shadow that darkened everything -- a bias gone wrong, a face read for the
// wrong direction -- fails the control rather than passing the shadow check.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "device/DeviceFixture.h"
#include "ubake/LightModel.h"
#include "urender/Device.h"
#include "urender/Shadows.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <set>
#include <string>
#include <vector>

using namespace uta::test::render;
using uta::urender::Camera;
using uta::urender::Config;
using uta::urender::Renderer;

namespace {

constexpr std::uint32_t WIDTH = 160;
constexpr std::uint32_t HEIGHT = 64;
constexpr Rgba WHITE{255, 255, 255, 255};

Config linearFrame() {
    Config config;
    config.width = WIDTH;
    config.height = HEIGHT;
    config.linearOutput = true;
    // UTA-0015: no haze. On a device whose tier draws fog, a shadowed light
    // scatters into it and lifts a shadowed pixel these cases read as dark.
    config.hazeScale = 0;
    return config;
}

/// A white square at x = 100, lit by `light`, with -- when `occluded` -- a small
/// square at x = 80 centred on (y, z) between the light and the square's centre.
uta::ubundle::Bundle squareLitBy(const uta::ubundle::Light& light, bool occluded, float y, float z,
                                 std::uint32_t occluderFlags = 0) {
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 100, 0, 0, 40, "white", 0);
    if (occluded) addSquare(geometry, 80, y, z, 6, "white", occluderFlags);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "white", WHITE);
    bundle.lights = std::vector{light};
    return bundle;
}

struct Pixel {
    std::uint32_t x, y;
};

std::uint8_t redAt(Renderer& renderer, const uta::ubundle::Bundle& bundle, Pixel pixel) {
    requireOk(renderer.draw(bundle, Camera{}));
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    return pixelAt(*pixels, WIDTH, pixel.x, pixel.y).r;
}

struct Case {
    const char* what;
    uta::ubundle::Light light;
    float occluderY, occluderZ;
    Pixel shadowed; ///< the square's centre, behind the occluder
    Pixel control;  ///< a point of the square the occluder does not hide from the light
};

void checkShadow(const Case& c) {
    CAPTURE(c.what);
    Renderer renderer = requireRenderer(linearFrame());
    const uta::ubundle::Bundle open = squareLitBy(c.light, false, c.occluderY, c.occluderZ);
    const uta::ubundle::Bundle blocked = squareLitBy(c.light, true, c.occluderY, c.occluderZ);

    const int litCentre = redAt(renderer, open, c.shadowed);
    const int litControl = redAt(renderer, open, c.control);
    const int darkCentre = redAt(renderer, blocked, c.shadowed);
    const int blockedControl = redAt(renderer, blocked, c.control);
    CAPTURE(litCentre, darkCentre, litControl, blockedControl);

    CHECK(litCentre > 60);
    CHECK(darkCentre < 10);
    // The shadow is where the occluder is, and nowhere else.
    CHECK(std::abs(blockedControl - litControl) <= 3);
    CHECK(litControl > 60);
}

uta::ubundle::Light pointAt(std::array<float, 3> location) {
    return steadyLight(location, 255, 64); // radius 1625
}

/// Adds far-off lights reaching nothing in view until even twice finer than
/// the tier's texel does not fit, so UTA-0303 plans `bundle`'s own lights at
/// the tier's texel. A tier's tile and atlas sides scale together, so the
/// count holds at each. Returns how many it added.
std::uint32_t crowdAtlas(uta::ubundle::Bundle& bundle) {
    const uta::ubundle::Light far = steadyLight({-100000, 0, 0}, 255, 255);
    const double half = uta::urender::shadowTileSize(far, uta::urender::SHADOW_UNITS_PER_TEXEL / 2);
    const auto fillers = static_cast<std::uint32_t>(
        double(uta::urender::SHADOW_ATLAS_SIZE) * uta::urender::SHADOW_ATLAS_SIZE / (6 * half * half)) + 1;
    for (std::uint32_t i = 0; i < fillers; ++i) {
        uta::ubundle::Light filler = far;
        filler.location[1] = 20000.0f * static_cast<float>(i);
        bundle.lights->push_back(filler);
    }
    return fillers;
}

} // namespace

TEST_CASE("SS 4.8: a surface behind an occluder is in a point light's shadow on its -Y face", "[device]") {
    removeDisplay();
    // Light up and to the right; the line to the square's centre crosses x = 80
    // at y = 30, and the shadow there ends at y = -12. From Medium up a lamp's
    // size (UTA-0296) softens it 12 further, to y = -24; the control point is
    // (100, -29, 0).
    checkShadow({"point light, -Y face", pointAt({60, 60, 0}), 30, 0, {80, 32}, {70, 32}});
}

TEST_CASE("SS 4.8: a surface behind an occluder is in a point light's shadow on its -Z face", "[device]") {
    removeDisplay();
    // Light above; the line crosses x = 80 at z = 30. The control point
    // (100, 1.6, -26.6) crosses it at z = 16.7, below the occluder's 24 to 36
    // by more than UTA-0307's soft edge reaches past the hard one.
    checkShadow({"point light, -Z face", pointAt({60, 0, 60}), 0, 30, {80, 32}, {80, 40}});
}

TEST_CASE("UTA-0168: a non-solid occluder casts no shadow and an unlit one still does", "[device]") {
    removeDisplay();
    // The -Y face case above, with the occluder's flags changed.
    const uta::ubundle::Light light = pointAt({60, 60, 0});
    const Pixel centre{80, 32};
    Renderer renderer = requireRenderer(linearFrame());
    const int lit = redAt(renderer, squareLitBy(light, false, 30, 0), centre);
    const int notSolid = redAt(renderer, squareLitBy(light, true, 30, 0, PF_NOT_SOLID), centre);
    const int unlit = redAt(renderer, squareLitBy(light, true, 30, 0, PF_UNLIT), centre);
    CAPTURE(lit, notSolid, unlit);
    CHECK(lit > 60);
    CHECK(std::abs(notSolid - lit) <= 3);
    CHECK(unlit < 10);
}

TEST_CASE("UTA-0585: a masked occluder's holes let the light through and its kept texels cast a shadow", "[device]") {
    removeDisplay();
    // The -Y face case above, with a masked occluder. Unmasked draws take a
    // shadow pipeline with no fragment stage; a masked one must still cut its
    // holes, at MASK_THRESHOLD (0.5): alpha 101 is a hole, alpha 161 is kept.
    const uta::ubundle::Light light = pointAt({60, 60, 0});
    const Pixel centre{80, 32};
    const auto masked = [&](const Rgba& occluder) {
        uta::ubundle::Geometry geometry;
        addSquare(geometry, 100, 0, 0, 40, "white", 0);
        addSquare(geometry, 80, 30, 0, 6, "occluder", PF_MASKED);
        uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
        addSolidMaterial(bundle, "white", WHITE);
        addSolidMaterial(bundle, "occluder", occluder);
        bundle.lights = std::vector{light};
        return bundle;
    };
    Renderer renderer = requireRenderer(linearFrame());
    const int lit = redAt(renderer, squareLitBy(light, false, 30, 0), centre);
    const int cut = redAt(renderer, masked({255, 255, 255, 101}), centre);
    const int kept = redAt(renderer, masked({255, 255, 255, 161}), centre);
    CAPTURE(lit, cut, kept);
    CHECK(lit > 60);
    CHECK(std::abs(cut - lit) <= 3);
    CHECK(kept < 10);
}

TEST_CASE("SS 4.8: a spotlight casts a shadow through its one tile", "[device]") {
    removeDisplay();
    uta::ubundle::Light spot = pointAt({60, 60, 0});
    spot.effect = 12; // LE_Spotlight
    spot.cone = 60;   // a half-angle of about 40 degrees
    // Yaw toward the square's centre: atan2(-60, 40) is -56.3 degrees.
    spot.rotation = {0, -10251, 0};
    checkShadow({"spotlight", spot, 30, 0, {80, 32}, {70, 32}});
}

TEST_CASE("SS 4.8: a still frame draws its tiles once and keeps showing the shadow", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(linearFrame());
    const uta::ubundle::Bundle blocked = squareLitBy(pointAt({60, 60, 0}), true, 30, 0);

    const int first = redAt(renderer, blocked, {80, 32});
    CHECK(renderer.lastFrameStats().renderedShadowTiles == 6u);
    const int second = redAt(renderer, blocked, {80, 32});
    CHECK(renderer.lastFrameStats().renderedShadowTiles == 0u);
    CAPTURE(first, second);
    CHECK(second < 10); // drawn from the kept tiles
    CHECK(second == first);
}

TEST_CASE("UTA-0351: the GPU times each step of a frame - and the shadow step costs what its tiles do", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(linearFrame());
    const uta::ubundle::Bundle blocked = squareLitBy(pointAt({60, 60, 0}), true, 30, 0);
    const auto shadows = static_cast<std::size_t>(uta::urender::GpuPass::Shadows);

    // redAt reads the frame back, which waits for it (UTA-0653), so the GPU's
    // figures are this frame's.
    (void)redAt(renderer, blocked, {80, 32});
    const uta::urender::FrameStats drawing = renderer.lastFrameStats();
    (void)redAt(renderer, blocked, {80, 32});
    const uta::urender::FrameStats keeping = renderer.lastFrameStats();
    // Lavapipe and every GPU this project tests on keep timestamps.
    REQUIRE(drawing.passesTimed);
    REQUIRE(keeping.passesTimed);
    CHECK(drawing.renderedShadowTiles == 6u);
    CHECK(keeping.renderedShadowTiles == 0u);
    for (const uta::urender::FrameStats& stats : {drawing, keeping}) {
        double sum = 0;
        for (const double milliseconds : stats.passMilliseconds) {
            CHECK(milliseconds >= 0);
            sum += milliseconds;
        }
        // UTA-0653: the frame's time is its first stamp to its last, which
        // the steps divide between them.
        CAPTURE(sum, stats.frameMilliseconds);
        CHECK(sum > 0);
        CHECK(sum == Catch::Approx(stats.frameMilliseconds).epsilon(1e-9));
    }
    CAPTURE(drawing.passMilliseconds[shadows], keeping.passMilliseconds[shadows]);
    CHECK(drawing.passMilliseconds[shadows] > keeping.passMilliseconds[shadows]);
}

TEST_CASE("UTA-0352: the host's steps are timed", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(linearFrame());
    const uta::ubundle::Bundle blocked = squareLitBy(pointAt({60, 60, 0}), true, 30, 0);

    (void)redAt(renderer, blocked, {80, 32});
    const uta::urender::FrameStats stats = renderer.lastFrameStats();
    REQUIRE(stats.passesTimed);
    double gpu = 0;
    for (const double milliseconds : stats.passMilliseconds) gpu += milliseconds;
    CAPTURE(stats.prepareMilliseconds, stats.recordMilliseconds, stats.waitMilliseconds, gpu);
    CHECK(stats.prepareMilliseconds > 0);
    CHECK(stats.recordMilliseconds > 0);
    CHECK(stats.waitMilliseconds >= 0);
    CHECK(gpu > 0);
}

TEST_CASE("UTA-0352: shader statistics come only when asked and only from a device that keeps them", "[device]") {
    removeDisplay();
    Renderer plain = requireRenderer(linearFrame());
    CHECK(plain.shaderStatistics().empty());

    uta::urender::Config config = linearFrame();
    config.shaderStatistics = true;
    config.tier = uta::urender::Tier::Ultra; // every pipeline the renderer can make, UTA-0273's included
    Renderer asked = requireRenderer(config);
    const std::vector<uta::urender::ShaderStatistics> stats = asked.shaderStatistics();
    const auto gpu = requireGpu(true);
    INFO("device " << asked.deviceName() << " keeps statistics: " << gpu->capturesShaderStatistics());
    REQUIRE(stats.empty() == !gpu->capturesShaderStatistics());
    if (stats.empty()) return; // lavapipe keeps none; RADV does

    // Every pipeline the renderer makes is reported, under its own name.
    std::set<std::string> pipelines;
    for (const uta::urender::ShaderStatistics& stage : stats) pipelines.insert(stage.pipeline);
    // Six scene, six glossy scene (UTA-0451, where highlights are on), two
    // refracting (UTA-0273, Ultra only), two depth, grass (UTA-0293, High and
    // up), and Pipelines::named's twenty others (UTA-0019 added the two shape
    // ones, UTA-0321 the corona, UTA-0053 the two FXAA ones, UTA-0585 the solid
    // shadow one, UTA-0470 the blast), and from Medium UTA-0291's ember,
    // UTA-0280's reaction and UTA-0054's four cut-out edges and contact pass.
    CHECK(pipelines.size() == 44);
    const auto sceneFragment = std::ranges::find_if(stats, [](const uta::urender::ShaderStatistics& stage) {
        return stage.pipeline == "scene opaque" && stage.stage == "fragment";
    });
    REQUIRE(sceneFragment != stats.end());
    CHECK_FALSE(sceneFragment->values.empty());
}

TEST_CASE("UTA-0307: a shadow edge slanting across the atlas texels is a straight line", "[device]") {
    // DM-Deck16]['s slime: an edge running diagonally over the shadow map's
    // texels followed them in a sawtooth, because a surface read the map once.
    // The occluder's top edge runs along the -Y face's view axis, so it lands
    // on the map as a line through the face's centre of slope 0.3, stepping
    // one texel in every three. On the square it is the straight line z = 12,
    // which the camera looks at close up, at the tier's coarsest texel.
    //
    // The occluder is three of squareLitBy's squares side by side, so its
    // shadow runs from y = -32 to 32 and its blurred sides stay well clear of
    // the 20 units in view: one square's reach to y = +-12 darkened the view's
    // edge columns less than fully and moved the edge found there.
    //
    // At Low, where a lamp has no size: from Medium up UTA-0296 softens this
    // edge over more than the view holds.
    removeDisplay();
    Config config = linearFrame();
    config.tier = uta::urender::Tier::Low;
    Renderer renderer = requireRenderer(config);
    const uta::ubundle::Light light = pointAt({60, 60, 0});
    uta::ubundle::Bundle open = squareLitBy(light, false, 0, 0);
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 100, 0, 0, 40, "white", 0);
    for (const float y : {20.0f, 30.0f, 40.0f}) addSquare(geometry, 80, y, 0, 6, "white", 0);
    uta::ubundle::Bundle blocked = bundleOf(std::move(geometry));
    addSolidMaterial(blocked, "white", WHITE);
    blocked.lights = std::vector{light};
    const std::uint32_t fillers = crowdAtlas(blocked);
    crowdAtlas(open);
    Camera camera;
    camera.rotation = {1245, 0, 0}; // up to z = 12 at x = 100: atan(12 / 100)
    camera.verticalFovDegrees = 4.6f; // 8 units of the square tall, 20 across
    requireOk(renderer.draw(open, camera));
    const auto unshadowed = renderer.readback();
    if (!unshadowed.has_value()) FAIL(unshadowed.error().message());
    requireOk(renderer.draw(blocked, camera));
    CHECK(renderer.lastFrameStats().renderedShadowTiles == 6u * (fillers + 1));
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());

    // Per column, the row where the light let through falls to half, to a
    // fraction of a row. Nothing but the one light lights the square, so the
    // shadowed frame over the unshadowed one is that fraction -- read from any
    // two rows, it would be off wherever a wide filter blurs either of them.
    const auto through = [&](std::uint32_t column, std::uint32_t row) {
        const double lit = pixelAt(*unshadowed, WIDTH, column, row).r;
        REQUIRE(lit > 60);
        return pixelAt(*pixels, WIDTH, column, row).r / lit;
    };
    std::vector<double> edge;
    for (std::uint32_t column = 0; column < WIDTH; ++column) {
        REQUIRE(through(column, 0) > 0.9);
        REQUIRE(through(column, HEIGHT - 1) < 0.1);
        for (std::uint32_t row = 1; row < HEIGHT; ++row) {
            const double below = through(column, row);
            if (below >= 0.5) continue;
            const double above = through(column, row - 1);
            edge.push_back(row - 1 + (above - 0.5) / (above - below));
            break;
        }
    }
    REQUIRE(edge.size() == WIDTH);

    // Its distance from the best straight line through it.
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (std::size_t i = 0; i < edge.size(); ++i) {
        sx += double(i);
        sy += edge[i];
        sxx += double(i) * double(i);
        sxy += double(i) * edge[i];
    }
    const double n = double(edge.size());
    const double slope = (n * sxy - sx * sy) / (n * sxx - sx * sx);
    const double offset = (sy - slope * sx) / n;
    double worst = 0;
    for (std::size_t i = 0; i < edge.size(); ++i)
        worst = std::max(worst, std::abs(edge[i] - (offset + slope * double(i))));
    // A texel is about 15 rows here. Measured on lavapipe: one read 7.3, four
    // weighted reads 3.7, an even 3x3 square of reads 2.4, the nine weighted
    // reads shadows.glsl takes 1.8 (1.1 on an RX 6600).
    CAPTURE(slope, offset, edge);
    CHECK(worst < 3.0);
}

TEST_CASE("UTA-0296: a live shadow's edge is sharp near its caster and soft far from it", "[device]") {
    removeDisplay();
    // A wall 100 ahead, lit from 100 behind the eye, half of it hidden by a
    // square whose edge is on the line from lamp to wall: just before the wall,
    // or close behind the eye, out of view. The edge falls on one column.
    const auto edgeWidth = [](Renderer& renderer, float occluderX) {
        uta::ubundle::Geometry geometry;
        addSquare(geometry, 100, 0, 0, 40, "white", 0);
        addSquare(geometry, occluderX, 60, 0, 60, "white", 0);
        uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
        addSolidMaterial(bundle, "white", WHITE);
        bundle.lights = std::vector{pointAt({-100, 0, 0})};
        requireOk(renderer.draw(bundle, Camera{}));
        const auto pixels = renderer.readback();
        if (!pixels.has_value()) FAIL(pixels.error().message());
        std::vector<int> row;
        // The mean of the rows about the middle, so the disc's grain averages out.
        for (std::uint32_t x = 0; x < WIDTH; ++x) {
            int sum = 0;
            for (std::uint32_t y = HEIGHT / 2 - 8; y < HEIGHT / 2 + 8; ++y) sum += pixelAt(*pixels, WIDTH, x, y).r;
            row.push_back(sum / 16);
        }
        const int lit = *std::ranges::max_element(row);
        CAPTURE(occluderX, row);
        CHECK(lit > 60);
        return std::ranges::count_if(row, [&](int v) { return v > lit / 10 && v < lit * 8 / 10; });
    };
    for (const auto tier : {uta::urender::Tier::Low, uta::urender::Tier::High}) {
        CAPTURE(static_cast<int>(tier));
        Config config = linearFrame();
        config.tier = tier;
        Renderer renderer = requireRenderer(config);
        const auto near = edgeWidth(renderer, 95);
        const auto far = edgeWidth(renderer, -20);
        CAPTURE(near, far);
        CHECK(near <= 2);
        if (tier == uta::urender::Tier::Low) CHECK(far <= 3); // no lamp size on Low
        else CHECK(far >= near + 3);
    }
}

TEST_CASE("SS 4.8: a grazing light with a coarse tile leaves a lit surface lit", "[device]") {
    // The case where a surface shadows itself. The light is nearly in the wall's
    // plane, and far enough from the camera to get the smallest tile, so one
    // texel spans several units of wall. There is no occluder at all: every
    // pixel must be what the light model gives, and a surface reading its own
    // depth as an occluder goes dark in bands. What keeps it lit is the tile
    // pass's slope-scaled depth bias, and this is the case that grades it.
    removeDisplay();
    Renderer renderer = requireRenderer(linearFrame());
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 2000, 0, 0, 600, "white", 0);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "white", WHITE);
    const uta::ubundle::Light light = steadyLight({1990, 0, 300}, 255, 20); // radius 525
    bundle.lights = std::vector{light};

    // The fixture is only as hard as its tile is coarse, so that is asserted.
    CHECK(uta::urender::shadowTileSize(light) == uta::urender::SMALLEST_SHADOW_TILE);
    // UTA-0303 would plan a lone light finer.
    const std::uint32_t fillers = crowdAtlas(bundle);

    requireOk(renderer.draw(bundle, Camera{}));
    CHECK(renderer.lastFrameStats().unshadowedLights == 0u);
    CHECK(renderer.lastFrameStats().renderedShadowTiles == 6u * (fillers + 1));
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());

    // Pixels across the part of the wall the light reaches: 2,500 units either
    // side at this distance across 160 columns, 2,000 above and below across 64
    // rows.
    for (const std::uint32_t column : {72u, 80u, 87u}) {
        for (const std::uint32_t row : {24u, 28u, 32u}) {
            const uta::ubake::Vec3 x{2000.0, ((column + 0.5) / WIDTH * 2 - 1) * 5000.0,
                                     -((row + 0.5) / HEIGHT * 2 - 1) * 2000.0};
            const double expected = litByte(uta::ubake::lightAt(light, x, {-1, 0, 0}).r);
            const int red = pixelAt(*pixels, WIDTH, column, row).r;
            CAPTURE(column, row, red, expected);
            CHECK(std::abs(red - expected) <= 3.0);
        }
    }
}

TEST_CASE("UTA-0182: a closed room lit by a lamp near one wall has no black pixel", "[device]") {
    // MH-!!![2-Much-Health-FIXED]'s tall room Brush58, light 80 and the
    // reproducing camera, measured on the bake. A lamp a few hundred units from
    // one wall, with a reach of thousands: far along that wall the light
    // grazes it, and the wall read its own stored depth as nearer than itself,
    // going black in straight-edged wedges. Every inner face of a closed box
    // faces a light inside it, and every corner is within this light's reach,
    // so no pixel may be black. The doorway gap is behind this camera.
    removeDisplay();
    Config config = linearFrame();
    config.width = 1280;
    config.height = 720;
    config.tier = uta::urender::Tier::High; // ut-shot's, which reproduced it
    Renderer renderer = requireRenderer(config);

    // The room's walls, floor and ceiling exactly as the bake stores them, to
    // the bit. Some corners sit a hair off the whole numbers, and that is what
    // reproduces the wedges: the same triangles with whole-number corners do
    // not, and dropping the floor's and ceiling's zero-area slivers changes
    // nothing.
    struct Triangle {
        std::array<std::array<float, 3>, 3> corners;
        std::array<float, 3> normal;
    };
    static const std::vector<Triangle> ROOM = {
        {{{{3072, 895.9998779296875f, 1536}, {3072, 1792, 1536}, {3072, 2048.000244140625f, 1536}}}, {0, 0, -1}},
        {{{{3072, 895.9998779296875f, 1536}, {3072, 2048.000244140625f, 1536}, {3072, 2944, 1536}}}, {0, 0, -1}},
        {{{{3072, 895.9998779296875f, 1536}, {3072, 2944, 1536}, {5120, 2944, 1536}}}, {0, 0, -1}},
        {{{{3072, 895.9998779296875f, 1536}, {5120, 2944, 1536}, {5120, 896.00006103515625f, 1536}}}, {0, 0, -1}},
        {{{{3072, 2944, -512}, {3072, 2048, -512}, {3072, 1792, -512}}}, {0, 0, 1}},
        {{{{3072, 2944, -512}, {3072, 1792, -512}, {3072, 895.9998779296875f, -512}}}, {0, 0, 1}},
        {{{{3072, 2944, -512}, {3072, 895.9998779296875f, -512}, {5120, 896.00006103515625f, -512}}}, {0, 0, 1}},
        {{{{3072, 2944, -512}, {5120, 896.00006103515625f, -512}, {5120, 2944, -512}}}, {0, 0, 1}},
        {{{{3072, 2944, -512}, {3072, 2944, 1536}, {3072, 2048.000244140625f, 1536}}}, {1, 0, 0}},
        {{{{3072, 2944, -512}, {3072, 2048.000244140625f, 1536}, {3072, 2048, -256}}}, {1, 0, 0}},
        {{{{3072, 2944, -512}, {3072, 2048, -256}, {3072, 2048, -512}}}, {1, 0, 0}},
        {{{{3072, 2048.000244140625f, 1536}, {3072, 1792, 1536}, {3072, 1792, -256}}}, {1, 0, 0}},
        {{{{3072, 2048.000244140625f, 1536}, {3072, 1792, -256}, {3072, 2048, -256}}}, {1, 0, 0}},
        {{{{3072, 1792, -256}, {3072, 1792, 1536}, {3072, 895.9998779296875f, 1536}}}, {1, 0, 0}},
        {{{{3072, 1792, -256}, {3072, 895.9998779296875f, 1536}, {3072, 895.9998779296875f, -512}}}, {1, 0, 0}},
        {{{{3072, 1792, -256}, {3072, 895.9998779296875f, -512}, {3072, 1792, -512}}}, {1, 0, 0}},
        {{{{3072, 895.9998779296875f, -512}, {3072, 895.9998779296875f, 1536}, {5120, 896.00006103515625f, 1536}}}, {0, 1, 0}},
        {{{{3072, 895.9998779296875f, -512}, {5120, 896.00006103515625f, 1536}, {5120, 896.00006103515625f, -512}}}, {0, 1, 0}},
        {{{{5120, 2944, -512}, {5120, 2944, 1536}, {3072, 2944, 1536}}}, {0, -1, 0}},
        {{{{5120, 2944, -512}, {3072, 2944, 1536}, {3072, 2944, -512}}}, {0, -1, 0}},
        {{{{5120, 896.00006103515625f, -512}, {5120, 896.00006103515625f, 1536}, {5120, 2944, 1536}}}, {-1, 0, 0}},
        {{{{5120, 896.00006103515625f, -512}, {5120, 2944, 1536}, {5120, 2944, -512}}}, {-1, 0, 0}},
    };
    uta::ubundle::Geometry geometry;
    for (const Triangle& triangle : ROOM) {
        for (const auto& corner : triangle.corners) {
            geometry.indices.push_back(static_cast<std::uint32_t>(geometry.vertices.size()));
            geometry.vertices.push_back({corner, triangle.normal, 0, 0});
        }
    }
    geometry.batches.push_back({"white", 0, 0, static_cast<std::uint32_t>(geometry.indices.size())});
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "white", WHITE);
    // Light 80's location to the bit: the wedges depend on it.
    bundle.lights = std::vector{steadyLight({4113.96240234375f, 2684.6787109375f, 0}, 48, 128)}; // radius 3225
    // UTA-0187: scene.frag raises light to DISPLAY_LIGHT_POWER, so the far
    // corners' light -- a
    // tenth of full reach, grazing -- reads below 8 at light 80's own strength
    // and cannot be told from a wedge. The wedges are depth, not strength, so
    // the light is scaled until every lit pixel reads above the threshold.
    bundle.lights->front().levelBrightness = 16.0f;

    Camera camera;
    camera.location = {3300, 1920, -420};
    camera.rotation = {5000, 1500, 0};
    // ut-shot's 100 degrees across, as a vertical angle at this aspect.
    camera.verticalFovDegrees = static_cast<float>(
        std::atan(std::tan(50.0 * std::numbers::pi / 180.0) * 720.0 / 1280.0) * 360.0 / std::numbers::pi);
    requireOk(renderer.draw(bundle, camera));
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());

    int black = 0;
    for (std::uint32_t y = 0; y < config.height; ++y)
        for (std::uint32_t x = 0; x < config.width; ++x)
            if (pixelAt(*pixels, config.width, x, y).r < 8) ++black;
    CAPTURE(black);
    CHECK(black == 0);
}

TEST_CASE("SS 6: lights the shadow atlas cannot hold are lit unshadowed and counted", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(linearFrame());
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 100, 0, 0, 40, "white", 0);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "white", WHITE);
    // Point lights at the widest radius byte, which UTA-0166 sizes at the
    // biggest tile an ordinary light asks for -- three more than the atlas has
    // room for, a point light taking six tiles.
    const std::uint32_t perSide =
        uta::urender::SHADOW_ATLAS_SIZE / uta::urender::shadowTileSize(steadyLight({0, 0, 0}, 10, 200));
    const std::uint32_t fit = perSide * perSide / 6;
    std::vector<uta::ubundle::Light> lights;
    for (std::uint32_t i = 0; i < fit + 3; ++i)
        lights.push_back(steadyLight({10.0f + static_cast<float>(i), 0, 0}, 10, 200));
    // Those that fit share one sum of light, so however many they are the
    // square stays short of white and the three more can show.
    for (uta::ubundle::Light& light : lights) light.levelBrightness = 3.6f / static_cast<float>(fit);
    bundle.lights = lights;

    requireOk(renderer.draw(bundle, Camera{}));
    CHECK(renderer.lastFrameStats().unshadowedLights == 3u);
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());

    // Lit all the same: brighter than by the lights that fit alone.
    lights.resize(fit);
    bundle.lights = lights;
    requireOk(renderer.draw(bundle, Camera{}));
    CHECK(renderer.lastFrameStats().unshadowedLights == 0u);
    const auto fitted = renderer.readback();
    if (!fitted.has_value()) FAIL(fitted.error().message());
    const int with = pixelAt(*pixels, WIDTH, 80, 32).r, without = pixelAt(*fitted, WIDTH, 80, 32).r;
    CAPTURE(with, without);
    REQUIRE(without < 250); // room to be brighter
    CHECK(with > without + 3);
}
