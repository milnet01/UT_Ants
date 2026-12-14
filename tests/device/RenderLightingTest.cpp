// Direct light through the draw path -- docs/specs/UTA-0014-vulkan-draw-path.md
// SS 4.6 and SS 6.
//
// INV-6 grades the light model in isolation. These cases grade what it cannot
// see: that a shaded pixel receives its light at all through the cluster lists,
// that SS 6's overflow is counted, and that a normal map tilts the lit side the
// way umat encoded it -- a sign error there looks like light from the wrong
// side, and nothing else here would notice.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "device/DeviceFixture.h"
#include "ubake/LightModel.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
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
    // UTA-0015: no haze. On a device whose tier draws fog, in-scattering adds
    // to a pixel these cases compare against the light model alone.
    config.hazeScale = 0;
    // UTA-0180: and Low, whose lit surfaces have no large-scale variation, for
    // the same reason. Unset, the tier is the device's: High on a GPU.
    config.tier = uta::urender::Tier::Low;
    return config;
}

/// The world point pixel (80, 32)'s centre sees on the plane x = 100: 250
/// units either side across 160 pixels, 100 above and below across 64.
uta::ubake::Vec3 centrePixelOnSquare() {
    return {100.0, (80.5 / WIDTH * 2 - 1) * 250.0, -(32.5 / HEIGHT * 2 - 1) * 100.0};
}

/// A white lit square facing the camera at x = 100, wearing `material`.
uta::ubundle::Bundle litSquare(const std::string& material) {
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 100, 0, 0, 40, material, 0);
    return bundleOf(std::move(geometry));
}

std::uint8_t redAtCentre(Renderer& renderer, const uta::ubundle::Bundle& bundle) {
    requireOk(renderer.draw(bundle, Camera{}));
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    return pixelAt(*pixels, WIDTH, 80, 32).r;
}

} // namespace

TEST_CASE("a lit surface receives its light through its own cluster's list", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(linearFrame());
    uta::ubundle::Bundle bundle = litSquare("white");
    addSolidMaterial(bundle, "white", WHITE);
    // Radius byte 1 is 50 units. It reaches the clusters around the square and
    // not the near, corner ones -- so a pixel reading any list but its own
    // misses the light. A radius covering the whole view would hide that.
    const uta::ubundle::Light light = steadyLight({95, 0, 0}, 128, 1);
    bundle.lights = std::vector{light};

    const std::uint8_t red = redAtCentre(renderer, bundle);
    // Reflectance 1 times the light, encoded by the _SRGB target (SS 4.10).
    const double expected = litByte(uta::ubake::lightAt(light, centrePixelOnSquare(), {-1, 0, 0}).r);
    CAPTURE(int(red), expected);
    CHECK(std::abs(red - expected) <= 2.0);
    CHECK(renderer.lastFrameStats().overflowedClusters == 0u);
}

TEST_CASE("UTA-0352: neighbouring clusters keep lists of their own", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(linearFrame());
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 100, 0, 0, 90, "white", 0);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "white", WHITE);
    // Two lights of radius 50, 100 units apart. Pixel 60's tile spans y -62.5
    // to -31.25 and pixel 99's 31.25 to 62.5, so each tile is reached by one
    // light only. The two clusters are three apart, in one workgroup of 32:
    // lists its invocations shared would light one pixel with the other's light.
    const uta::ubundle::Light left = steadyLight({95, -50, 0}, 128, 1);
    const uta::ubundle::Light right = steadyLight({95, 50, 0}, 128, 1);
    bundle.lights = std::vector{left, right};

    requireOk(renderer.draw(bundle, Camera{}));
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    const auto onSquare = [](std::uint32_t x) {
        return uta::ubake::Vec3{100.0, ((x + 0.5) / WIDTH * 2 - 1) * 250.0, -(32.5 / HEIGHT * 2 - 1) * 100.0};
    };
    for (const auto& [x, light] : {std::pair{60u, left}, std::pair{99u, right}}) {
        const std::uint8_t red = pixelAt(*pixels, WIDTH, x, 32).r;
        const double expected = litByte(uta::ubake::lightAt(light, onSquare(x), {-1, 0, 0}).r);
        CAPTURE(x, int(red), expected);
        CHECK(expected > 50);
        CHECK(std::abs(red - expected) <= 2.0);
    }
}

TEST_CASE("UTA-0162 INV-8: a strip lights a pixel near its far end through the cluster lists", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(linearFrame());
    uta::ubundle::Bundle bundle = litSquare("white");
    addSolidMaterial(bundle, "white", WHITE);
    // Radius byte 1 is 50 units, as the first case's. The strip runs from 400
    // units before the square to 5 before it, along the view axis: the pixel is
    // within 50 of its far end and 400 from its location, so a cluster that
    // tested the sphere at the location would list no light here.
    uta::ubundle::Light strip = steadyLight({-305, 0, 0}, 128, 1);
    strip.strip = uta::ubundle::STRIP_LEADER;
    strip.stripFrom = {-305, 0, 0};
    strip.stripTo = {95, 0, 0};
    bundle.lights = std::vector{strip};

    const std::uint8_t red = redAtCentre(renderer, bundle);
    const double expected = litByte(uta::ubake::lightAt(strip, centrePixelOnSquare(), {-1, 0, 0}).r);
    CAPTURE(int(red), expected);
    CHECK(expected > 100);
    CHECK(std::abs(red - expected) <= 2.0);
}

TEST_CASE("UTA-0156 INV-14: a zone's ambient no longer lights a surface", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(linearFrame());
    // No light and no probe, so the zone's ambient bytes are all there is, and
    // since UTA-0292 they light nothing. The square is in zone 1, so a shader
    // still reading zone 0's zeros could not pass for one that dropped the term.
    const auto squareInZone = [](std::uint8_t brightness, std::uint32_t polyFlags) {
        uta::ubundle::Geometry geometry;
        addSquare(geometry, 100, 0, 0, 40, "white", polyFlags);
        for (uta::ubundle::GeometryVertex& vertex : geometry.vertices) vertex.zone = 1;
        uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
        addSolidMaterial(bundle, "white", WHITE);
        // Hue 0 at saturation 255 is white (UTA-0112 SS 4.3).
        bundle.zones = std::vector<uta::ubundle::Zone>{{0, 0, 0}, {brightness, 0, 255}};
        return bundle;
    };

    // Brightness 40 lit the square to about a third before UTA-0292.
    CHECK(int(redAtCentre(renderer, squareInZone(40, 0))) == 0);

    // An unlit surface still draws its base colour, ambient or none.
    constexpr std::uint32_t PF_UNLIT = 0x00400000u;
    CHECK(int(redAtCentre(renderer, squareInZone(128, PF_UNLIT))) == 255);
}

TEST_CASE("UTA-0180: a lit surface's brightness varies slowly across the world from Medium", "[device]") {
    removeDisplay();
    // Even bounced light alone, so a lit square reads the same wherever it
    // stands at Low.
    // From Medium a slow change in world space moves a lit point's brightness
    // by at most VARIATION_AMPLITUDE either way, so copies of the square far
    // apart read differently. Four copies, so two noise values that happen to
    // match cannot pass the case on their own.
    constexpr double VARIATION_AMPLITUDE = 0.3; // variation.glsl's
    const auto squareAt = [](float y) {
        uta::ubundle::Geometry geometry;
        addSquare(geometry, 100, y, 0, 40, "white", 0);
        uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
        addSolidMaterial(bundle, "white", WHITE);
        // 0.25 keeps the lit value well below 1, where the readback would clip.
        addEvenProbes(bundle, {100, y - 40, -40}, {100, y + 40, 40}, 0.25F);
        return bundle;
    };
    const auto redsOf = [&](Renderer& renderer) {
        std::vector<int> reds;
        for (const float y : {0.0F, 2000.0F, 4000.0F, 6000.0F}) {
            Camera camera;
            camera.location = {0, y, 0};
            requireOk(renderer.draw(squareAt(y), camera));
            const auto pixels = renderer.readback();
            if (!pixels.has_value()) FAIL(pixels.error().message());
            reds.push_back(pixelAt(*pixels, WIDTH, 80, 32).r);
        }
        return reds;
    };
    Renderer low = requireRenderer(linearFrame()); // Low, as linearFrame sets
    Config mediumFrame = linearFrame();
    mediumFrame.tier = uta::urender::Tier::Medium;
    Renderer medium = requireRenderer(mediumFrame);
    const std::vector<int> still = redsOf(low);
    const std::vector<int> varied = redsOf(medium);
    CAPTURE(still, varied);
    for (const int red : still) CHECK(red == still[0]);
    CHECK(std::ranges::any_of(varied, [&](int red) { return red != varied[0]; }));
    // In linear light the change is at most the amplitude; the readback is
    // sRGB-encoded, so the bound is taken through srgbByte, plus a level.
    const double c = still[0] / 255.0;
    const double linear = c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    for (const int red : varied) {
        CHECK(red <= srgbByte(linear * (1 + VARIATION_AMPLITUDE)) + 2);
        CHECK(red >= srgbByte(linear * (1 - VARIATION_AMPLITUDE)) - 2);
    }
}

namespace {

/// UTA-0315: material `id`, a 16x16 picture dark on its left half and light on
/// its right, with every level down to 1x1, so the level two above the last
/// (4x4) holds the two halves as patches.
void addHalvesMaterial(uta::ubundle::Bundle& bundle, const std::string& id, const Rgba& dark, const Rgba& light) {
    if (!bundle.materials) bundle.materials.emplace();
    if (!bundle.textures) bundle.textures.emplace();
    bundle.materials->push_back({id, false});
    uta::ubundle::CompressedTexture texture{.name = id + ":base", .format = uta::ubundle::BlockFormat::BC7,
                                            .width = 16, .height = 16, .sourceWidth = 16, .sourceHeight = 16,
                                            .mipCount = 5, .blocks = {}};
    const auto append = [&](const std::vector<std::byte>& block) {
        texture.blocks.insert(texture.blocks.end(), block.begin(), block.end());
    };
    for (int row = 0; row < 4; ++row) // 16x16: four columns of blocks
        for (int column = 0; column < 4; ++column) append(bc7Solid(column < 2 ? dark : light));
    for (int row = 0; row < 2; ++row) // 8x8
        for (int column = 0; column < 2; ++column) append(bc7Solid(column < 1 ? dark : light));
    append(bc7TwoTone(dark, light, 0xCCCC));               // 4x4: columns 2 and 3 light
    append(bc7TwoTone(dark, light, 0xEEEE));               // 2x2 in a block: column 1 light, 2 and 3 unread
    append(bc7Solid({127, 127, 127, 255}));                // 1x1
    bundle.textures->push_back(std::move(texture));
}

} // namespace

TEST_CASE("UTA-0315: from Medium a picture repeated wide loses the patch in every repeat", "[device]") {
    removeDisplay();
    // A square 160 units across at x = 100, its picture repeated `repeats`
    // times each way; the pixel row through its middle crosses the halves.
    // Dark and light are read at a quarter and three quarters of the second
    // repeat, inside each half and clear of the 4x4 level's blend.
    // Each half within PATCH_MOST of the 1x1 mean (127): in linear light
    // 0.13 and 0.31 against 0.21, so neither correction is capped.
    constexpr Rgba DARK{101, 101, 101, 255};
    constexpr Rgba LIGHT{151, 151, 151, 255};
    const auto ratioOf = [&](uta::urender::Tier tier, float repeats) {
        uta::ubundle::Geometry geometry;
        addSquare(geometry, 100, 0, 0, 80, "halves", 0);
        for (auto& vertex : geometry.vertices) {
            vertex.u *= repeats;
            vertex.v *= repeats;
        }
        uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
        addHalvesMaterial(bundle, "halves", DARK, LIGHT);
        addEvenProbes(bundle, {100, -80, -80}, {100, 80, 80}, 0.25F);
        Config config = linearFrame();
        config.tier = tier;
        Renderer renderer = requireRenderer(config);
        requireOk(renderer.draw(bundle, Camera{}));
        const auto pixels = renderer.readback();
        if (!pixels.has_value()) FAIL(pixels.error().message());
        // u runs with world y; pixel x sees y = (x + 0.5) / WIDTH * 500 - 250.
        const float repeatWidth = 160.0F / repeats;
        const auto columnAt = [&](float along) {
            const float y = -80.0F + (std::min(repeats, 2.0F) - 1.0F + along) * repeatWidth;
            return static_cast<std::uint32_t>((y + 250.0F) / 500.0F * WIDTH);
        };
        constexpr std::uint32_t MIDDLE_ROW = HEIGHT / 2;
        const double dark = pixelAt(*pixels, WIDTH, columnAt(0.25F), MIDDLE_ROW).r;
        const double light = pixelAt(*pixels, WIDTH, columnAt(0.75F), MIDDLE_ROW).r;
        REQUIRE(dark > 0);
        return light / dark;
    };
    const double wideLow = ratioOf(uta::urender::Tier::Low, 4);
    const double wideMedium = ratioOf(uta::urender::Tier::Medium, 4);
    const double onceLow = ratioOf(uta::urender::Tier::Low, 1);
    const double onceMedium = ratioOf(uta::urender::Tier::Medium, 1);
    CAPTURE(wideLow, wideMedium, onceLow, onceMedium);
    // At Low each half keeps its own brightness, repeated or not.
    CHECK(wideLow > 1.4);
    CHECK(onceLow > 1.4);
    // From Medium the wide floor's halves meet the picture's mean; UTA-0180's
    // drift, over 1024 units, moves two points 40 apart by far less than this.
    CHECK(wideMedium < 1.1);
    // A picture drawn once, as a sign is, keeps its halves.
    CHECK(onceMedium > 0.8 * onceLow);
}

TEST_CASE("a flat normal map lights exactly as the surface's own normal", "[device]") {
    // umat writes zero tilt as the byte 128 (127.5 * 0 + 128), so that is what
    // must decode to zero. A light nearly in the surface's plane is where a
    // small tilt shows: its incidence is a sixtieth, and reading 128 as
    // 2 * 128 / 255 - 1 would brighten it by a fifth.
    removeDisplay();
    Renderer renderer = requireRenderer(linearFrame());
    uta::ubundle::Bundle bundle = litSquare("flat");
    addNormalMappedMaterial(bundle, "flat", WHITE, 128, 128);
    const uta::ubundle::Light light = steadyLight({99, 0, 60}, 255, 64);
    bundle.lights = std::vector{light};

    const std::uint8_t red = redAtCentre(renderer, bundle);
    const double expected = litByte(uta::ubake::lightAt(light, centrePixelOnSquare(), {-1, 0, 0}).r);
    CAPTURE(int(red), expected);
    CHECK(std::abs(red - expected) <= 2.0);
}

TEST_CASE("a light behind the surface adds nothing", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(linearFrame());
    uta::ubundle::Bundle bundle = litSquare("white");
    addSolidMaterial(bundle, "white", WHITE);
    bundle.lights = std::vector{steadyLight({150, 0, 0}, 255, 64)};
    CHECK(redAtCentre(renderer, bundle) == 0);
}

TEST_CASE("SS 6: a cluster reached by more lights than its cap drops some and says so", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(linearFrame());
    uta::ubundle::Bundle bundle = litSquare("white");
    addSolidMaterial(bundle, "white", WHITE);

    // Every light reaches every cluster near the square, so a cluster holds
    // all of them or overflows. 64 is the cap (SS 4.6).
    const auto lightsNearTheSquare = [](std::size_t count) {
        std::vector<uta::ubundle::Light> lights;
        for (std::size_t i = 0; i < count; ++i)
            lights.push_back(steadyLight({60.0f, static_cast<float>(i % 8) - 4.0f, static_cast<float>(i) * 0.125f}, 4, 64));
        return lights;
    };

    // UTA-0653: the GPU's figures are the newest finished frame's, so each
    // draw is finished before they are read.
    bundle.lights = lightsNearTheSquare(64);
    requireOk(renderer.draw(bundle, Camera{}));
    requireOk(renderer.finish());
    CHECK(renderer.lastFrameStats().overflowedClusters == 0u);

    bundle.lights = lightsNearTheSquare(70);
    requireOk(renderer.draw(bundle, Camera{}));
    requireOk(renderer.finish());
    CHECK(renderer.lastFrameStats().overflowedClusters > 0u);
    // Lighting degrades; nothing fails -- the square is still lit.
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    CHECK(pixelAt(*pixels, WIDTH, 80, 32).r > 0);
}

TEST_CASE("UTA-0309: an overflowing cluster drops the lights that give it least", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(linearFrame());
    uta::ubundle::Bundle bundle = litSquare("white");
    addSolidMaterial(bundle, "white", WHITE);

    // 64 dim lights just behind the square, inside the centre pixel's cluster:
    // they reach it and fill its cap, and light nothing, since the surface
    // faces away from them. One brighter light 80 units in front lights the
    // pixel. It is the furthest from the cluster's centre, so dropping by
    // distance loses it and the pixel goes black; dropping the faintest keeps
    // it. Turning the camera moves a cluster, so a rule by distance changes
    // which lights a far wall keeps -- what MH-'Z-FALKENSTINE showed.
    std::vector<uta::ubundle::Light> lights;
    for (std::size_t row = 0; row < 8; ++row)
        for (std::size_t column = 0; column < 8; ++column)
            lights.push_back(steadyLight({104.0f, 0.5f + static_cast<float>(column) * 0.375f,
                                          -1.0f - static_cast<float>(row) * 0.375f},
                                         4, 64));
    const uta::ubundle::Light front = steadyLight({20, 0, 0}, 128, 64);
    lights.push_back(front);
    bundle.lights = lights;

    const std::uint8_t red = redAtCentre(renderer, bundle);
    CHECK(renderer.lastFrameStats().overflowedClusters > 0u);
    const double expected = litByte(uta::ubake::lightAt(front, centrePixelOnSquare(), {-1, 0, 0}).r);
    CAPTURE(int(red), expected);
    CHECK(std::abs(red - expected) <= 2.0);
}

TEST_CASE("a normal map tilts the lit side the way umat encodes it", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(linearFrame());

    // 217 is umat's byte for +0.7. The square's u runs toward +Y on screen and
    // its v runs down, so umat's +X tilts toward +Y and its +Y toward +Z.
    const auto brightness = [&](std::uint8_t normalX, std::uint8_t normalY, std::array<float, 3> lightAt) {
        uta::ubundle::Bundle bundle = litSquare("tilted");
        addNormalMappedMaterial(bundle, "tilted", WHITE, normalX, normalY);
        bundle.lights = std::vector{steadyLight(lightAt, 255, 64)};
        return redAtCentre(renderer, bundle);
    };

    const int towardPlusY = brightness(217, 128, {90, 40, 0});
    const int towardMinusY = brightness(217, 128, {90, -40, 0});
    CAPTURE(towardPlusY, towardMinusY);
    CHECK(towardPlusY > towardMinusY + 40);

    const int towardPlusZ = brightness(128, 217, {90, 0, 40});
    const int towardMinusZ = brightness(128, 217, {90, 0, -40});
    CAPTURE(towardPlusZ, towardMinusZ);
    CHECK(towardPlusZ > towardMinusZ + 40);
}

// UTA-0053's emissive bloom. A square 25 units either side of the view axis at
// x = 100 covers columns 72 to 88 and rows 24 to 40; column 93 is five pixels
// past its right edge, where only the cleared background is drawn.
TEST_CASE("UTA-0053: an emissive surface glows past its own edge", "[device]") {
    removeDisplay();
    Renderer renderer = requireRenderer(linearFrame());
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 100, 0, 0, 25, "lamp", 0);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addEmissiveMaterial(bundle, "lamp", {0, 0, 0, 0}, WHITE);

    requireOk(renderer.draw(bundle, Camera{}));
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    CHECK(int(pixelAt(*pixels, WIDTH, 80, 32).r) == 255);
    const int past = pixelAt(*pixels, WIDTH, 93, 32).r;
    CAPTURE(past);
    CHECK(past > 2);
}

TEST_CASE("UTA-0053: a brightly lit surface with no emission does not glow", "[device]") {
    // The same square lit to white by a light and emitting nothing: the pixel
    // past its edge stays the cleared background, so only emission feeds bloom.
    removeDisplay();
    Renderer renderer = requireRenderer(linearFrame());
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 100, 0, 0, 25, "white", 0);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "white", WHITE);
    bundle.lights = std::vector{steadyLight({95, 0, 0}, 255, 64)};

    requireOk(renderer.draw(bundle, Camera{}));
    const auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    // Brightly lit, as bright as the glowing square's source; it need not clip.
    CHECK(int(pixelAt(*pixels, WIDTH, 80, 32).r) > 200);
    CHECK(int(pixelAt(*pixels, WIDTH, 93, 32).r) == 0);
}
