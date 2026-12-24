// UTA-0014 INV-6 -- docs/specs/UTA-0014-vulkan-draw-path.md SS 4.6.
//
// The shading pass's direct light equals ubake::lightAt within SS 4.6's fixed
// 1e-3, over a case table covering each light effect the model distinguishes
// -- LE_None, LE_StaticSpot (8), LE_Spotlight (12), LE_NonIncidence (13),
// LE_Cylinder (17) --
// and the d == 0 case UTA-0112 SS 4.3 singles out.
//
// THE REAL SHADER. The kernel includes shaders/light.glsl, the file the shading
// pass includes, and the lights reach it through urender::drawnLights, the
// conversion the renderer uploads with. No C++ copy of the model exists to
// grade instead (SS 3 decision 5).
//
// 1e-3 IS A CEILING SET BY THE SPEC, NOT CALIBRATED HERE. A measured deviation
// above it fails, and raising it is a finding rather than a fix.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "device/ComputeFixture.h"
#include "device/DeviceFixture.h"
#include "ubake/LightModel.h"
#include "ubundle/Sky.h"
#include "urender/Lights.h"
#include "urender/ShaderTypes.h"

#include "light_parity.comp.spv.h"
#include "painted_sky.comp.spv.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <map>
#include <vector>

using uta::ubake::Vec3;
using uta::ubundle::Light;
namespace gpu = uta::urender::gpu;

namespace {

struct LightCase {
    gpu::Light light;
    std::array<float, 4> x;
    std::array<float, 4> n;
};
static_assert(sizeof(LightCase) == 128);
static_assert(offsetof(LightCase, x) == 96);
static_assert(offsetof(LightCase, n) == 112);

// UTA-0156 SS 4.5: DM-Deck16][ carries 0.8 and DM-Fetid 1.4; 1 is the default.
constexpr std::array<float, 3> LEVEL_BRIGHTNESSES = {1.0f, 0.8f, 1.4f};

constexpr double TOLERANCE = 1e-3; // SS 4.6

std::array<float, 3> normalised(double x, double y, double z) {
    const double length = std::sqrt(x * x + y * y + z * z);
    return {static_cast<float>(x / length), static_cast<float>(y / length), static_cast<float>(z / length)};
}

} // namespace

TEST_CASE("INV-6: the shading pass's light equals ubake's lightAt within 1e-3", "[device]") {
    uta::test::render::removeDisplay();

    // 255 is UTA-0338's sun, whose distance is ignored and whose direction is its rotation.
    const std::array<std::uint8_t, 6> effects = {0, 8, 12, 13, 17, uta::ubundle::SUN_EFFECT};
    const std::array<std::uint8_t, 6> hues = {0, 43, 100, 170, 213, 255};
    const std::array<std::uint8_t, 3> saturations = {0, 90, 255};
    const std::array<std::uint8_t, 4> cones = {0, 32, 128, 250};
    const std::array<std::array<std::int32_t, 3>, 4> rotations = {{{0, 0, 0}, {4096, 12000, 0}, {-8000, 40000, 900},
                                                                   {16384, 0, 0}}};
    // How far along the radius the point sits: at the light, inside, at each
    // end of LE_Cylinder's fade (UTA-0156), and beyond it.
    const std::array<double, 6> reach = {0.0, 0.1, 0.5, 0.92, 0.97, 1.2};

    uta::ubundle::Bundle bundle;
    bundle.lights.emplace();
    std::vector<std::array<float, 3>> points;
    std::vector<std::array<float, 3>> normals;
    std::size_t index = 0;
    for (const std::uint8_t effect : effects) {
        for (std::size_t variant = 0; variant < 60; ++variant, ++index) {
            Light light;
            light.exportIndex = static_cast<std::uint32_t>(index);
            light.type = 1; // steady: drawnLights gives it a scalar of exactly 1
            light.effect = effect;
            light.hue = hues[variant % hues.size()];
            light.saturation = saturations[(variant / 2) % saturations.size()];
            light.brightness = variant % 3 == 0 ? 255 : static_cast<std::uint8_t>(40 + variant);
            light.radius = static_cast<std::uint8_t>(variant % 2 == 0 ? 12 : 200);
            light.cone = cones[(variant / 3) % cones.size()];
            // A spot of cone 0 lights nothing, so only a fog volume draws it
            // (UTA-0562); give it one, as the shader must still light nothing.
            if (uta::ubundle::isSpotEffect(effect) && light.cone == 0) light.volumeRadius = 16;
            light.rotation = rotations[(variant / 5) % rotations.size()];
            light.location = {static_cast<float>(100 + 13 * variant), static_cast<float>(-250 + 7 * variant), 64.0f};
            light.levelBrightness = LEVEL_BRIGHTNESSES[(variant / 7) % LEVEL_BRIGHTNESSES.size()];

            // A direction from the light toward the point, and a normal
            // facing it, across it, or away from it.
            const double radius = uta::ubake::lightRadius(light.radius);
            const std::array<float, 3> away = normalised(std::cos(variant * 0.7), std::sin(variant * 0.7),
                                                         std::sin(variant * 1.3) * 0.6);
            const double distance = reach[variant % reach.size()] * radius;
            points.push_back({static_cast<float>(light.location[0] + away[0] * distance),
                              static_cast<float>(light.location[1] + away[1] * distance),
                              static_cast<float>(light.location[2] + away[2] * distance)});
            switch (variant % 3) {
            case 0: normals.push_back(normalised(-away[0], -away[1], -away[2])); break;
            case 1: normals.push_back(normalised(-away[1], away[0], 0.3)); break;
            default: normals.push_back(normalised(away[0], away[1], away[2])); break;
            }
            bundle.lights->push_back(light);
        }
    }

    // UTA-0162 INV-6: strip leaders of every effect a strip may carry, placed so
    // the segment's nearest point clamps to its start, falls between, and clamps
    // to its end.
    const std::array<std::uint8_t, 3> stripEffects = {0, 13, 17};
    const std::array<double, 3> alongs = {-0.3, 0.4, 1.3};
    const std::size_t firstStrip = bundle.lights->size();
    for (const std::uint8_t effect : stripEffects) {
        for (std::size_t variant = 0; variant < 30; ++variant, ++index) {
            Light light;
            light.exportIndex = static_cast<std::uint32_t>(index);
            light.type = 1;
            light.effect = effect;
            light.hue = hues[variant % hues.size()];
            light.saturation = saturations[(variant / 2) % saturations.size()];
            light.brightness = variant % 4 == 0 ? 255 : static_cast<std::uint8_t>(60 + variant);
            light.radius = static_cast<std::uint8_t>(variant % 2 == 0 ? 12 : 200);
            light.location = {static_cast<float>(-300 + 11 * variant), static_cast<float>(90 - 5 * variant), 48.0f};
            light.levelBrightness = LEVEL_BRIGHTNESSES[(variant / 7) % LEVEL_BRIGHTNESSES.size()];

            const double radius = uta::ubake::lightRadius(light.radius);
            const double length = 0.8 * radius;
            const std::array<float, 3> along = normalised(std::cos(variant * 1.1), std::sin(variant * 1.1), 0.2);
            const std::array<float, 3> side = normalised(-along[1], along[0], 0.0);
            light.strip = uta::ubundle::STRIP_LEADER;
            light.stripFrom = light.location;
            light.stripTo = {static_cast<float>(light.location[0] + along[0] * length),
                             static_cast<float>(light.location[1] + along[1] * length),
                             static_cast<float>(light.location[2] + along[2] * length)};

            const double u = alongs[variant % alongs.size()];
            // Never 0: a point ON the segment has no direction to the light, and
            // its computed nearest point differs from it by rounding, so float
            // and double take different sides of lightAt's d == 0 rule there.
            // A point light's d == 0 cases above copy the location exactly.
            const double offset = reach[1 + (variant / 3) % 3] * radius * 0.5;
            points.push_back({static_cast<float>(light.location[0] + along[0] * length * u + side[0] * offset),
                              static_cast<float>(light.location[1] + along[1] * length * u + side[1] * offset),
                              static_cast<float>(light.location[2] + along[2] * length * u + side[2] * offset)});
            switch ((variant / 5) % 3) {
            case 0: normals.push_back(normalised(-side[0], -side[1], 0.3)); break;
            case 1: normals.push_back(normalised(along[0], along[1], along[2])); break;
            default: normals.push_back(normalised(side[0], side[1], -0.3)); break;
            }
            bundle.lights->push_back(light);
        }
    }

    const std::vector<gpu::Light> uploaded = uta::urender::drawnLights(bundle, 0.0);
    REQUIRE(uploaded.size() == bundle.lights->size());
    std::vector<LightCase> cases;
    for (std::size_t i = 0; i < uploaded.size(); ++i)
        cases.push_back({uploaded[i], {points[i][0], points[i][1], points[i][2], 1}, {normals[i][0], normals[i][1],
                                                                                      normals[i][2], 0}});

    const std::vector<std::byte> output = uta::test::render::runCompute(
        light_parity_comp_spv, {std::as_bytes(std::span(cases))}, cases.size() * 4 * sizeof(float),
        static_cast<std::uint32_t>(cases.size()));

    double worst = 0;
    std::map<std::uint8_t, std::size_t> lit;       // per effect, cases the light reached
    std::map<std::uint8_t, std::size_t> litStrips; // the same, over UTA-0162's strip cases
    std::size_t atTheLight = 0;
    for (std::size_t i = 0; i < cases.size(); ++i) {
        const Light& light = (*bundle.lights)[i];
        // The CPU sees exactly the floats the GPU saw.
        const Vec3 x{points[i][0], points[i][1], points[i][2]};
        const Vec3 n{normals[i][0], normals[i][1], normals[i][2]};
        const uta::ubake::Rgb expected = uta::ubake::lightAt(light, x, n);
        std::array<float, 4> actual{};
        std::memcpy(actual.data(), output.data() + i * sizeof(actual), sizeof(actual));

        // As ints: Catch2 prints a uint8_t as a character, not a number.
        CAPTURE(i, int(light.effect), int(light.hue), int(light.saturation), int(light.brightness),
                int(light.radius), int(light.cone), light.levelBrightness);
        CAPTURE(expected.r, expected.g, expected.b, actual[0], actual[1], actual[2]);
        CHECK(std::abs(actual[0] - expected.r) <= TOLERANCE);
        CHECK(std::abs(actual[1] - expected.g) <= TOLERANCE);
        CHECK(std::abs(actual[2] - expected.b) <= TOLERANCE);
        worst = std::max({worst, std::abs(actual[0] - expected.r), std::abs(actual[1] - expected.g),
                          std::abs(actual[2] - expected.b)});
        if (expected.r + expected.g + expected.b > 0) ++(i < firstStrip ? lit : litStrips)[light.effect];
        if (i < firstStrip && points[i] == light.location) ++atTheLight;
    }
    INFO("worst deviation " << worst);
    for (const std::uint8_t effect : stripEffects) {
        CAPTURE(int(effect));
        CHECK(litStrips[effect] >= 10);
    }

    // The table is not vacuous: every effect lit something, and d == 0 is in it.
    for (const std::uint8_t effect : effects) {
        CAPTURE(int(effect));
        CHECK(lit[effect] >= 10);
    }
    CHECK(atTheLight >= 4);
}

// UTA-0288: UT99's falloff is exactly 0 at a light's radius, but in float
// 1 + 2v^3 - 3v^2 can round to a few 1e-8 below it just inside. The shading
// pass raises the summed light to a power, and a negative base gave NaN pixels
// -- black specks on AS-Overlord. No light may put negative light anywhere.
TEST_CASE("UTA-0288: no light is negative just inside its radius", "[device]") {
    uta::test::render::removeDisplay();

    // Far from the origin, as a map's lights are, so the point's coordinates
    // round the way a real surface's do.
    const std::array<float, 3> at = {444.84f, 4536.89f, -1053.56f};
    uta::ubundle::Bundle bundle;
    bundle.lights.emplace();
    std::vector<LightCase> cases;
    std::size_t nearEdge = 0;
    for (std::uint32_t radius = 0; radius < 256; ++radius) {
        Light light;
        light.exportIndex = radius;
        light.type = 1;
        light.brightness = 255;
        light.saturation = 255;
        light.radius = static_cast<std::uint8_t>(radius);
        light.location = at;
        bundle.lights->push_back(light);
    }
    const std::vector<gpu::Light> uploaded = uta::urender::drawnLights(bundle, 0.0);
    REQUIRE(uploaded.size() == 256);
    for (std::uint32_t radius = 0; radius < 256; ++radius) {
        const double reach = uta::ubake::lightRadius(static_cast<std::uint8_t>(radius));
        for (std::uint32_t direction = 0; direction < 8; ++direction) {
            const std::array<float, 3> away = normalised(std::cos(direction * 0.9), std::sin(direction * 0.9),
                                                         std::sin(direction * 1.7) * 0.5);
            // Stepping in from the radius a float ulp at a time.
            float distance = static_cast<float>(reach);
            for (std::uint32_t step = 0; step < 32; ++step) {
                distance = std::nextafter(distance, 0.0f);
                const std::array<float, 3> x = {static_cast<float>(at[0] + away[0] * double(distance)),
                                                static_cast<float>(at[1] + away[1] * double(distance)),
                                                static_cast<float>(at[2] + away[2] * double(distance))};
                const double dx = double(x[0]) - at[0], dy = double(x[1]) - at[1], dz = double(x[2]) - at[2];
                const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (d < reach && d > 0.999 * reach) ++nearEdge;
                // Facing the light, so the incidence is 1 and only the falloff
                // decides the sign.
                cases.push_back({uploaded[radius], {x[0], x[1], x[2], 1}, {-away[0], -away[1], -away[2], 0}});
            }
        }
    }

    const std::vector<std::byte> output = uta::test::render::runCompute(
        light_parity_comp_spv, {std::as_bytes(std::span(cases))}, cases.size() * 4 * sizeof(float),
        static_cast<std::uint32_t>(cases.size()));

    std::size_t negative = 0;
    std::size_t first = cases.size();
    std::array<float, 4> worst{};
    for (std::size_t i = 0; i < cases.size(); ++i) {
        std::array<float, 4> actual{};
        std::memcpy(actual.data(), output.data() + i * sizeof(actual), sizeof(actual));
        if (actual[0] >= 0 && actual[1] >= 0 && actual[2] >= 0) continue;
        ++negative;
        if (first == cases.size()) {
            first = i;
            worst = actual;
        }
    }
    CAPTURE(cases.size(), first, worst[0], worst[1], worst[2]);
    CHECK(negative == 0);
    // The sweep is not vacuous: most of its points sit just inside a radius.
    CHECK(nearEdge >= cases.size() / 2);
}

TEST_CASE("UTA-0350 INV-6: the shader's painted sky equals paintedSkyLight", "[device]") {
    // sky.glsl's gradient and fade, at the clouds' mean cover, against the
    // C++ the probe bake reads -- below, at and above the horizon, through the
    // fade, and straight up and down, under two skies.
    struct SkyCase {
        std::array<float, 4> top;
        std::array<float, 4> horizonAndClouds;
        std::array<float, 4> d;
    };
    const std::array<uta::ubundle::PaintedSky, 2> skies = {
        uta::ubundle::PaintedSky{.top = {0.04f, 0.19f, 0.58f}, .horizon = {0.45f, 0.66f, 0.85f}, .clouds = 0.2f},
        uta::ubundle::PaintedSky{.top = {0.9f, 0.1f, 0.3f}, .horizon = {0.0f, 1.0f, 0.5f}, .clouds = 1.0f}};
    const std::array<double, 10> heights = {-1.0, -0.5, 0.0, 0.01, 0.05, 0.1, 0.135, 0.2, 0.6, 1.0};
    std::vector<SkyCase> cases;
    std::vector<std::array<double, 3>> directions;
    for (const auto& sky : skies)
        for (const double z : heights) {
            const std::array<float, 3> d = normalised(std::abs(z) == 1 ? 0.0 : 0.6, std::sqrt(std::max(0.0, 1.0 - z * z - 0.36)), z);
            directions.push_back({d[0], d[1], d[2]});
            cases.push_back({{sky.top[0], sky.top[1], sky.top[2], 0},
                             {sky.horizon[0], sky.horizon[1], sky.horizon[2], sky.clouds},
                             {d[0], d[1], d[2], 0}});
        }

    const std::vector<std::byte> output = uta::test::render::runCompute(
        painted_sky_comp_spv, {std::as_bytes(std::span(cases))}, cases.size() * 4 * sizeof(float),
        static_cast<std::uint32_t>(cases.size()));

    for (std::size_t i = 0; i < cases.size(); ++i) {
        const std::array<float, 3> expected =
            uta::ubundle::paintedSkyLight(skies[i / heights.size()], directions[i]);
        std::array<float, 4> actual{};
        std::memcpy(actual.data(), output.data() + i * sizeof(actual), sizeof(actual));
        CAPTURE(i, directions[i][2], expected[0], expected[1], expected[2], actual[0], actual[1], actual[2]);
        for (std::size_t c = 0; c < 3; ++c) CHECK(std::abs(actual[c] - expected[c]) <= 1e-4);
    }
}
