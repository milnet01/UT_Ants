// Which lights the direct term draws, and SS 4.9's scalar --
// docs/specs/UTA-0014-vulkan-draw-path.md SS 4.6 and SS 4.9.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "urender/Lights.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

using uta::ubundle::Light;
using uta::urender::drawnLights;
using uta::urender::flickerOf;

namespace {

Light lightOfType(std::uint8_t type, std::uint32_t exportIndex) {
    Light light;
    light.exportIndex = exportIndex;
    light.type = type;
    light.brightness = 200;
    light.saturation = 255;
    light.radius = 32;
    return light;
}

} // namespace

TEST_CASE("every LITE light draws but backdrop lights", "[render]") {
    uta::ubundle::Bundle bundle;
    bundle.lights.emplace();
    bundle.lights->push_back(lightOfType(1, 10));  // steady
    bundle.lights->push_back(lightOfType(6, 11));  // LT_BackdropLight: lights only the sky
    bundle.lights->push_back(lightOfType(2, 13));  // pulsing
    bundle.lights->push_back(lightOfType(200, 14)); // past the last ELightType

    const auto drawn = drawnLights(bundle, 0.0);
    REQUIRE(drawn.size() == 3u);
    CHECK(drawn[0].brightness == 200u);
    CHECK(drawn[1].shadowFace == -1);
}

TEST_CASE("UTA-0718: a light whose place is not finite does not draw", "[render]") {
    uta::ubundle::Bundle bundle;
    bundle.lights.emplace();
    for (std::uint32_t i = 0; i < 4; ++i) bundle.lights->push_back(lightOfType(1, 10 + i));
    (*bundle.lights)[0].location[2] = std::numeric_limits<float>::quiet_NaN();
    (*bundle.lights)[1].location[0] = std::numeric_limits<float>::infinity();
    (*bundle.lights)[2].strip = uta::ubundle::STRIP_LEADER;
    (*bundle.lights)[2].stripTo[1] = std::numeric_limits<float>::quiet_NaN();
    CHECK(uta::urender::directLights(bundle).size() == 1u);
    CHECK(drawnLights(bundle, 0.0).size() == 1u);
}

TEST_CASE("UTA-0438 INV-2: special-lit lights draw after the ordinary ones", "[render]") {
    // They light only PF_SpecialLit surfaces, so the clusters skip their range.
    uta::ubundle::Bundle bundle;
    bundle.lights.emplace();
    Light special = lightOfType(1, 10);
    special.specialLit = true;
    special.radius = 50;
    special.volumeRadius = 40; // UTA-0438 SS 3 decision 3: it never glows in fog
    special.volumeBrightness = 90;
    bundle.lights->push_back(special);
    bundle.lights->push_back(lightOfType(1, 11));
    Light dark = special;
    dark.brightness = 0; // lights nothing, and its fog volume is dropped
    bundle.lights->push_back(dark);
    Light second = special;
    second.radius = 60;
    bundle.lights->push_back(second);
    bundle.lights->push_back(lightOfType(2, 12));

    const auto drawn = drawnLights(bundle, 0.0);
    REQUIRE(drawn.size() == 4u);
    CHECK(uta::urender::specialLightCount(bundle) == 2u);
    CHECK(drawn[0].radius == 32u);
    CHECK(drawn[1].radius == 32u);
    CHECK(drawn[2].radius == 50u);
    CHECK(drawn[3].radius == 60u);
    CHECK(drawn[2].volumeRadius == 0u);
    CHECK(drawn[2].volumeBrightness == 0u);
    CHECK(uta::urender::drawnIndices(bundle)
          == std::vector<std::uint32_t>{2, 0, uta::urender::gpu::NONE, 3, 1});
    CHECK(uta::urender::directLights(bundle)[2].specialLit);
}

TEST_CASE("UTA-0438 INV-2: a bundle with no special-lit light keeps LITE order", "[render]") {
    uta::ubundle::Bundle bundle;
    bundle.lights.emplace();
    bundle.lights->push_back(lightOfType(1, 10));
    bundle.lights->push_back(lightOfType(6, 11));
    bundle.lights->push_back(lightOfType(2, 12));
    CHECK(uta::urender::specialLightCount(bundle) == 0u);
    CHECK(uta::urender::drawnIndices(bundle) == std::vector<std::uint32_t>{0, uta::urender::gpu::NONE, 1});
}

TEST_CASE("a drawn light carries its LITE numbers unconverted", "[render]") {
    // SS 3 decision 5: the shader turns UT99's numbers into light, so nothing
    // on the CPU may have turned them into anything else first.
    Light light = lightOfType(1, 7);
    light.location = {12.5f, -8.0f, 300.25f};
    light.rotation = {1024, -2048, 4096};
    light.effect = 12;
    light.hue = 77;
    light.saturation = 91;
    light.brightness = 150;
    light.radius = 44;
    light.cone = 33;
    light.volumeRadius = 13; // UTA-0015 SS 4.4
    light.volumeBrightness = 21;
    light.volumeFog = 5;
    uta::ubundle::Bundle bundle;
    bundle.lights = std::vector{light};

    const auto drawn = drawnLights(bundle, 0.0);
    CHECK(drawn.at(0).volumeRadius == 13u);
    CHECK(drawn.at(0).volumeBrightness == 21u);
    CHECK(drawn.at(0).volumeFog == 5u);
    REQUIRE(drawn.size() == 1u);
    CHECK(drawn[0].location == light.location);
    CHECK(drawn[0].pitch == 1024);
    CHECK(drawn[0].yaw == -2048);
    CHECK(drawn[0].effect == 12u);
    CHECK(drawn[0].hue == 77u);
    CHECK(drawn[0].saturation == 91u);
    CHECK(drawn[0].brightness == 150u);
    CHECK(drawn[0].radius == 44u);
    CHECK(drawn[0].cone == 33u);
    CHECK(drawn[0].flicker == 1.0f);
}

TEST_CASE("UTA-0162 INV-7: an absorbed light is not drawn and a leader draws its segment", "[render]") {
    Light leader = lightOfType(1, 10);
    leader.location = {500, 0, 100};
    leader.strip = uta::ubundle::STRIP_LEADER;
    leader.stripFrom = {0, 0, 100};
    leader.stripTo = {1000, -20, 100};
    Light absorbed = lightOfType(1, 11);
    absorbed.strip = uta::ubundle::STRIP_ABSORBED;
    uta::ubundle::Bundle bundle;
    bundle.lights = std::vector{leader, absorbed, lightOfType(1, 12)};

    CHECK(uta::urender::directLights(bundle).size() == 2u);
    const auto drawn = drawnLights(bundle, 0.0);
    REQUIRE(drawn.size() == 2u);
    CHECK(drawn[0].location == leader.stripFrom);
    CHECK(drawn[0].span == std::array<float, 3>{1000, -20, 0});
    CHECK(drawn[1].location == std::array<float, 3>{});
    CHECK(drawn[1].span == std::array<float, 3>{});
}

TEST_CASE("UTA-0169: a brightness-0 light is not drawn unless it holds a fog volume", "[render]") {
    Light dark = lightOfType(1, 10);
    dark.brightness = 0;
    Light fogOnly = lightOfType(1, 11);
    fogOnly.brightness = 0;
    fogOnly.volumeRadius = 16;
    fogOnly.volumeFog = 40;
    uta::ubundle::Bundle bundle;
    bundle.lights = std::vector{dark, fogOnly, lightOfType(1, 12)};

    const auto direct = uta::urender::directLights(bundle);
    REQUIRE(direct.size() == 2u);
    CHECK(direct[0].exportIndex == 11u);
    CHECK(direct[1].exportIndex == 12u);
    CHECK(drawnLights(bundle, 0.0).size() == 2u);
}

TEST_CASE("UTA-0562: a light draws directly where litDirectly lights it or it holds a fog volume", "[render]") {
    // UTA-0326 SS 4.1: which lights light a surface is litDirectly's rule. The
    // direct term adds only UTA-0169's fog volume, and never for a backdrop,
    // absorbed or special-lit light.
    using uta::urender::drawsDirectly;
    Light spot = lightOfType(1, 10);
    spot.effect = uta::ubundle::LE_SPOTLIGHT;
    spot.cone = 0; // lights no point
    Light fogSpot = spot;
    fogSpot.volumeRadius = 16;
    Light openSpot = spot;
    openSpot.cone = 32;
    Light backdrop = lightOfType(uta::urender::LT_BACKDROP_LIGHT, 11);
    backdrop.brightness = 0;
    backdrop.volumeRadius = 16;
    Light absorbed = lightOfType(1, 12);
    absorbed.brightness = 0;
    absorbed.strip = uta::ubundle::STRIP_ABSORBED;
    absorbed.volumeRadius = 16;
    Light special = lightOfType(1, 13);
    special.brightness = 0;
    special.specialLit = true;
    special.volumeRadius = 16;

    CHECK_FALSE(drawsDirectly(spot));
    CHECK(drawsDirectly(fogSpot));
    CHECK(drawsDirectly(openSpot));
    CHECK_FALSE(drawsDirectly(backdrop));
    CHECK_FALSE(drawsDirectly(absorbed));
    CHECK_FALSE(drawsDirectly(special));
    // With no fog volume the two rules are one.
    for (const Light& light : {spot, openSpot, lightOfType(1, 14), lightOfType(uta::urender::LT_BACKDROP_LIGHT, 15)})
        CHECK(drawsDirectly(light) == uta::ubundle::litDirectly(light));
}

TEST_CASE("SS 4.9: a steady light's scalar is exactly 1 at any time", "[render]") {
    // Steady, and the types this item does not vary: none, the palette types,
    // and a byte past the last ELightType.
    for (const std::uint8_t type : {1, 0, 8, 9, 200}) {
        CAPTURE(type);
        for (const double seconds : {0.0, 0.37, 12.5, 9999.0}) CHECK(flickerOf(lightOfType(type, 1), seconds) == 1.0f);
    }
}

TEST_CASE("UTA-0217: a flicker at a negative or huge time stays within 0 and 1", "[render]") {
    // ut-shot --light-time and pinLightSeconds take any finite time. Run under
    // UBSan: the flicker's step was a negative double cast to an unsigned one.
    const Light flicker = lightOfType(4, 3);
    float lowest = 2, highest = -1;
    for (int step = 0; step < 400; ++step) {
        const float scalar = flickerOf(flicker, -5.0 - step * 0.01);
        lowest = std::min(lowest, scalar);
        highest = std::max(highest, scalar);
    }
    CHECK(lowest >= 0.0f);
    CHECK(highest <= 1.0f);
    CHECK(highest - lowest > 0.05f);
    for (const double seconds : {1e300, -1e300}) {
        const float scalar = flickerOf(flicker, seconds);
        CHECK(scalar >= 0.0f);
        CHECK(scalar <= 1.0f);
    }
}

TEST_CASE("SS 4.9: a varying light varies within 0 and 1", "[render]") {
    for (const std::uint8_t type : {2, 3, 4, 5, 7}) {
        CAPTURE(type);
        float lowest = 2, highest = -1;
        for (int step = 0; step < 400; ++step) {
            const float scalar = flickerOf(lightOfType(type, 3), step * 0.01);
            lowest = std::min(lowest, scalar);
            highest = std::max(highest, scalar);
        }
        CHECK(lowest >= 0.0f);
        CHECK(highest <= 1.0f);
        CHECK(highest - lowest > 0.05f);
    }
}

TEST_CASE("UTA-0263 INV-5: a steady light a flame names flickers with it and no other does", "[render][flames]") {
    // docs/specs/UTA-0263-shader-flames.md SS 4.5. Light 0 is steady and a
    // flame names it; light 1 is steady and none does; light 2 pulses and a
    // flame names it; light 3 is steady and named only by the second of two
    // flames, whose seed it must follow -- the lower-indexed record wins.
    uta::ubundle::Bundle bundle;
    bundle.lights.emplace();
    bundle.lights->push_back(lightOfType(1, 10));
    bundle.lights->push_back(lightOfType(1, 11));
    bundle.lights->push_back(lightOfType(2, 12));
    bundle.lights->push_back(lightOfType(1, 13));
    bundle.flames.emplace();
    const auto flame = [](std::uint32_t seed, std::int32_t light) {
        uta::ubundle::Flame out;
        out.width = 32;
        out.height = 64;
        out.seed = seed;
        out.light = light;
        return out;
    };
    bundle.flames->push_back(flame(5, 0));
    bundle.flames->push_back(flame(6, 2));
    bundle.flames->push_back(flame(7, 3));
    bundle.flames->push_back(flame(8, 3));

    float lowest = 1;
    float highest = 0;
    for (int step = 0; step < 400; ++step) {
        const double seconds = step * 0.01;
        const auto drawn = drawnLights(bundle, seconds);
        REQUIRE(drawn.size() == 4u);
        CHECK(drawn[0].flicker >= 0.8f);
        CHECK(drawn[0].flicker <= 1.0f);
        lowest = std::min(lowest, drawn[0].flicker);
        highest = std::max(highest, drawn[0].flicker);
        CHECK(drawn[1].flicker == 1.0f);
        CHECK(drawn[2].flicker == flickerOf((*bundle.lights)[2], seconds));
        CHECK(drawn[3].flicker == uta::urender::flameFlickerOf(7, seconds));
    }
    // It breathes: over four seconds it moves by more than a twentieth.
    CHECK(highest - lowest > 0.05f);
}

TEST_CASE("UTA-0263: a flame's flicker is smooth and its own", "[render][flames]") {
    // SS 4.5: smooth noise, not LT_FLICKER's twenty jumps a second. At 100
    // samples a second no step moves by more than a fiftieth, and two seeds
    // do not move together: over ten seconds their correlation is weak.
    using uta::urender::flameFlickerOf;
    float largestStep = 0;
    double sumA = 0, sumB = 0, sumAA = 0, sumBB = 0, sumAB = 0;
    constexpr int SAMPLES = 1000;
    for (int step = 1; step <= SAMPLES; ++step) {
        const double seconds = step * 0.01;
        largestStep = std::max(largestStep, std::abs(flameFlickerOf(5, seconds) - flameFlickerOf(5, seconds - 0.01)));
        const double a = flameFlickerOf(5, seconds);
        const double b = flameFlickerOf(6, seconds);
        sumA += a, sumB += b, sumAA += a * a, sumBB += b * b, sumAB += a * b;
    }
    const double covariance = sumAB / SAMPLES - (sumA / SAMPLES) * (sumB / SAMPLES);
    const double spreadA = std::sqrt(sumAA / SAMPLES - (sumA / SAMPLES) * (sumA / SAMPLES));
    const double spreadB = std::sqrt(sumBB / SAMPLES - (sumB / SAMPLES) * (sumB / SAMPLES));
    const double correlation = covariance / (spreadA * spreadB);
    INFO("correlation of seeds 5 and 6: " << correlation);
    CHECK(largestStep < 0.02f);
    CHECK(std::abs(correlation) < 0.4);
    // A pinned time may be negative or huge (UTA-0217).
    for (const double seconds : {-5.0, 1e300, -1e300})
        for (const std::uint32_t seed : {0u, 5u, 0xffffffffu}) {
            const float value = flameFlickerOf(seed, seconds);
            CHECK(value >= 0.8f);
            CHECK(value <= 1.0f);
        }
}

namespace {

/// A placement of class 0 at `exportIndex`, with DrawScale set to `scale`
/// when given.
uta::ubundle::ActorPlacement placedAt(std::uint32_t exportIndex, std::optional<float> scale) {
    uta::ubundle::ActorPlacement actor;
    actor.exportIndex = exportIndex;
    actor.path = "mylevel.light" + std::to_string(exportIndex);
    if (scale) actor.properties.push_back({"DrawScale", 0, uta::ubundle::ValueKind::Float, *scale});
    return actor;
}

/// A bundle whose one class, a Light, defaults DrawScale to 0.25.
uta::ubundle::Bundle coronaBundle() {
    uta::ubundle::Bundle bundle;
    bundle.lights.emplace();
    bundle.placements.emplace();
    uta::ubundle::ActorClass light;
    light.path = "engine.light";
    light.resolved = true;
    light.defaults.push_back({"DrawScale", 0, uta::ubundle::ValueKind::Float, 0.25f});
    bundle.placements->classes.push_back(light);
    return bundle;
}

} // namespace

TEST_CASE("UTA-0321: every lit bCorona light has a corona and no other light does", "[render]") {
    uta::ubundle::Bundle bundle = coronaBundle();
    Light corona = lightOfType(1, 10);
    corona.corona = true;
    bundle.lights->push_back(corona);
    bundle.lights->push_back(lightOfType(1, 11)); // no bCorona
    Light dark = corona;
    dark.exportIndex = 12;
    dark.brightness = 0; // a glow of nothing
    bundle.lights->push_back(dark);
    Light absorbed = corona; // UTA-0162: lit by its row's leader, yet the original glows at it
    absorbed.exportIndex = 13;
    absorbed.strip = uta::ubundle::STRIP_ABSORBED;
    absorbed.hue = 40;
    bundle.lights->push_back(absorbed);

    const auto coronas = uta::urender::coronaInstances(bundle, 0.0);
    REQUIRE(coronas.size() == 2u);
    CHECK(coronas[0].brightness == 200u);
    CHECK(coronas[1].hue == 40u);
}

TEST_CASE("UTA-0321: a corona's DrawScale is the light's own then its class's then Actor's", "[render]") {
    uta::ubundle::Bundle bundle = coronaBundle();
    for (std::uint32_t index : {10u, 11u, 12u}) {
        Light light = lightOfType(1, index);
        light.corona = true;
        bundle.lights->push_back(light);
    }
    bundle.placements->actors.push_back(placedAt(10, 0.1f)); // its own
    bundle.placements->actors.push_back(placedAt(11, {}));   // its class's
    // 12 has no placement at all.

    const auto coronas = uta::urender::coronaInstances(bundle, 0.0);
    REQUIRE(coronas.size() == 3u);
    CHECK(coronas[0].scale == 0.1f);
    CHECK(coronas[1].scale == 0.25f);
    CHECK(coronas[2].scale == uta::urender::DEFAULT_DRAW_SCALE);
}

TEST_CASE("UTA-0321: a corona with a scale that is not finite and above 0 is not drawn", "[render]") {
    uta::ubundle::Bundle bundle = coronaBundle();
    for (std::uint32_t index : {10u, 11u, 12u}) {
        Light light = lightOfType(1, index);
        light.corona = true;
        bundle.lights->push_back(light);
    }
    bundle.placements->actors.push_back(placedAt(10, std::nanf("")));
    bundle.placements->actors.push_back(placedAt(11, -0.5f));
    bundle.placements->actors.push_back(placedAt(12, 0.0f));
    CHECK(uta::urender::coronaInstances(bundle, 0.0).empty());
}

TEST_CASE("UTA-0321: a corona flickers with its light and the level's brightness", "[render]") {
    uta::ubundle::Bundle bundle = coronaBundle();
    Light pulse = lightOfType(2, 10); // LT_Pulse
    pulse.corona = true;
    pulse.levelBrightness = 2.0f;
    bundle.lights->push_back(pulse);
    for (const double seconds : {0.0, 0.3, 0.7}) {
        const auto coronas = uta::urender::coronaInstances(bundle, seconds);
        REQUIRE(coronas.size() == 1u);
        CHECK(coronas[0].strength == flickerOf(pulse, seconds) * 2.0f);
    }
}

TEST_CASE("UTA-0562: a corona breathes with the flame its light flickers with", "[render][flames]") {
    // UTA-0263 SS 4.5: a steady light a flame names takes the flame's flicker,
    // and its corona the same. A pulsing light a flame names keeps its pulse.
    uta::ubundle::Bundle bundle = coronaBundle();
    Light steady = lightOfType(1, 10);
    steady.corona = true;
    steady.levelBrightness = 2.0f;
    bundle.lights->push_back(steady);
    Light pulse = lightOfType(2, 11);
    pulse.corona = true;
    bundle.lights->push_back(pulse);
    bundle.flames.emplace();
    for (const std::int32_t light : {0, 1}) {
        uta::ubundle::Flame flame;
        flame.width = 32;
        flame.height = 64;
        flame.seed = 5 + static_cast<std::uint32_t>(light);
        flame.light = light;
        bundle.flames->push_back(flame);
    }
    for (int step = 0; step < 100; ++step) {
        const double seconds = step * 0.04;
        const auto coronas = uta::urender::coronaInstances(bundle, seconds);
        const auto drawn = drawnLights(bundle, seconds);
        REQUIRE(coronas.size() == 2u);
        REQUIRE(drawn.size() == 2u);
        CHECK(coronas[0].strength == uta::urender::flameFlickerOf(5, seconds) * 2.0f);
        CHECK(coronas[0].strength == drawn[0].flicker * 2.0f);
        CHECK(coronas[1].strength == flickerOf(pulse, seconds));
    }
}

TEST_CASE("UTA-0510: a corona carries the material its Skin's path names", "[render]") {
    uta::ubundle::Bundle bundle = coronaBundle();
    for (std::uint32_t index : {10u, 11u, 12u}) {
        Light light = lightOfType(1, index);
        light.corona = true;
        bundle.lights->push_back(light);
    }
    uta::ubundle::ActorPlacement known = placedAt(10, {});
    known.properties.push_back({"Skin", 0, uta::ubundle::ValueKind::Object, std::string{"genfx.lensflar.3"}});
    uta::ubundle::ActorPlacement unknown = placedAt(11, {});
    unknown.properties.push_back({"Skin", 0, uta::ubundle::ValueKind::Object, std::string{"genfx.missing"}});
    bundle.placements->actors.push_back(known);
    bundle.placements->actors.push_back(unknown);
    bundle.placements->actors.push_back(placedAt(12, {})); // Skin None

    std::vector<std::string> asked;
    const auto material = [&asked](const std::string& id) -> std::uint32_t {
        asked.push_back(id);
        return id == "genfx.lensflar.3" ? 7u : uta::urender::gpu::NONE;
    };
    const auto coronas = uta::urender::coronaInstances(bundle, 0.0, material);
    REQUIRE(coronas.size() == 3u);
    CHECK(coronas[0].material == 7u);
    CHECK(coronas[1].material == uta::urender::gpu::NONE);
    CHECK(coronas[2].material == uta::urender::gpu::NONE);
    CHECK(asked == std::vector<std::string>{"genfx.lensflar.3", "genfx.missing"}); // never for None
    // With no lookup, every corona draws the round glow.
    CHECK(uta::urender::coronaInstances(bundle, 0.0)[0].material == uta::urender::gpu::NONE);
}


TEST_CASE("UTA-0680: a corona the level's BSP hides from the eye is not drawn", "[render]") {
    // UT99 draws a corona only where its line check from the eye to the light
    // crosses no solid. Empty for x > 0 and x < -10; solid between.
    uta::ubundle::Bundle bundle = coronaBundle();
    for (std::uint32_t index : {10u, 11u}) {
        Light light = lightOfType(1, index);
        light.corona = true;
        bundle.lights->push_back(light);
    }
    (*bundle.lights)[0].location = {-20, 0, 0}; // behind the slab, as Light29 behind Frigate's cabin wall
    (*bundle.lights)[1].location = {50, 0, 0};  // on the eye's side
    uta::ubundle::CollisionNode wall;
    wall.normal = {1, 0, 0};
    wall.back = 1;
    wall.outlineCount = 3; // a CSG node: its front is empty
    uta::ubundle::CollisionNode far = wall;
    far.normal = {-1, 0, 0};
    far.distance = 10;
    far.back = -1;
    bundle.collision.emplace();
    bundle.collision->level.nodes = {wall, far};

    const std::array<float, 3> eye{100, 0, 0};
    const auto seen = uta::urender::coronaInstances(bundle, 0.0, {}, eye);
    REQUIRE(seen.size() == 1u);
    CHECK(seen[0].location == std::array<float, 3>{50, 0, 0});
    // From beyond the slab's far side, the near lamp is the hidden one.
    const auto fromBehind = uta::urender::coronaInstances(bundle, 0.0, {}, std::array<float, 3>{-100, 0, 0});
    REQUIRE(fromBehind.size() == 1u);
    CHECK(fromBehind[0].location == std::array<float, 3>{-20, 0, 0});
    // With no eye, or a bundle with no collision, nothing is hidden.
    CHECK(uta::urender::coronaInstances(bundle, 0.0).size() == 2u);
    bundle.collision.reset();
    CHECK(uta::urender::coronaInstances(bundle, 0.0, {}, eye).size() == 2u);
}
