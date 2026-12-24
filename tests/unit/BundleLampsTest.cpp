// UTA-0256's container cases: the LAMP section, LPRB's added-lamp cubes and
// SMSK's lamp light range -- INV-3.
//
// docs/specs/UTA-0256-added-lamps.md SS 4.2.
//
// THE GOLDEN ARRAY IS AUTHORED FROM SS 4.2, never produced by `write`, for
// BundleTextureTest.cpp's reason: a transposition present in both the reader
// and the writer round-trips perfectly.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator, so
// a name carrying one silently matches nothing when run by name.

#include "ubundle/Bundle.h"

#include "Bytes.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using uta::ErrorCode;
using uta::testing::Bytes;
using uta::ubundle::AddedLamp;
using uta::ubundle::Bundle;
using uta::ubundle::Flame;
using uta::ubundle::FlameLook;
using uta::ubundle::Geometry;
using uta::ubundle::GeometryBatch;
using uta::ubundle::GeometryVertex;
using uta::ubundle::Light;
using uta::ubundle::LightProbe;
using uta::ubundle::LightProbes;
using uta::ubundle::MaterialRecord;
using uta::ubundle::Origin;
using uta::ubundle::read;
using uta::ubundle::write;

namespace {

/// MATS with "a", no flame look, then "b", a flame whose ramp is all zero --
/// BundleFlamesTest.cpp's.
Bytes matsPayload() {
    Bytes out;
    out.u32(2);
    out.str("a");
    out.u8(0); // metallic
    out.u8(0); // parallaxDepth
    out.u8(0); // flame: none
    out.u8(0); // liquid: none
    out.u8(0); // fire: none
    out.u8(0); // tile kind: Fixed
    for (int i = 0; i < 32; ++i) out.u8(0);
    out.u8(0); // pane: no -- UTA-0272
    out.u8(0); // acid: not said -- UTA-0686
    out.str("b");
    out.u8(0);
    out.u8(0);
    out.u8(1); // flame: a look follows
    for (int i = 0; i < 24; ++i) out.f32(0.0f);
    out.u8(0);
    out.u8(0);
    out.u8(0);
    for (int i = 0; i < 32; ++i) out.u8(0);
    out.u8(0); // pane: no
    out.u8(0); // acid: not said -- UTA-0686
    return out;
}

std::vector<MaterialRecord> materials() {
    return {MaterialRecord{"a", false, 0, std::nullopt}, MaterialRecord{"b", false, 0, FlameLook{}}};
}

/// A light with every byte field different, so a swap shows.
Light goldenLight() {
    Light light;
    light.exportIndex = 41;
    light.location = {-1100.5f, 900.0f, 200.25f};
    light.rotation = {1, 16384, -3};
    light.type = 1;
    light.effect = 2;
    light.brightness = 200;
    light.hue = 24;
    light.saturation = 90;
    light.radius = 32;
    light.period = 7;
    light.phase = 8;
    light.cone = 9;
    light.volumeBrightness = 10;
    light.volumeRadius = 11;
    light.volumeFog = 12;
    light.specialLit = false;
    light.actorShadows = true;
    light.corona = false;
    light.lensFlare = true;
    light.levelBrightness = 1.5f;
    return light;
}

/// One triangle in one batch of material "a".
Geometry goldenShape() {
    Geometry shape;
    shape.vertices = {GeometryVertex{{0, 0, 1}, {0, 0, 1}, 0.5f, 0.25f, 0, {}},
                      GeometryVertex{{4, 0, 1}, {0, 0, 1}, 1, 0, 0, {}},
                      GeometryVertex{{0, 4, 1}, {0, 0, 1}, 0, 1, 0, {}}};
    shape.indices = {0, 1, 2};
    shape.batches = {GeometryBatch{"a", 0x40, 0, 3, {}}};
    return shape;
}

std::vector<AddedLamp> golden() {
    AddedLamp first{goldenLight(), goldenShape(), {Flame{1, {1.0f, 2.0f, 3.0f}, 8.0f, 24.0f, 5, -1}}};
    AddedLamp second{goldenLight(), Geometry{}, {Flame{1, {-1.0f, -2.0f, -3.0f}, 4.0f, 12.0f, 6, -1}}};
    second.light.exportIndex = 7; // a lamp keeps its template's slot; LAMP has no order
    return {first, second};
}

void putLight(Bytes& out, const Light& light) {
    out.u32(light.exportIndex);
    for (const float part : light.location) out.f32(part);
    for (const std::int32_t part : light.rotation) out.i32(part);
    for (const std::uint8_t field : {light.type, light.effect, light.brightness, light.hue, light.saturation,
                                     light.radius, light.period, light.phase, light.cone, light.volumeBrightness,
                                     light.volumeRadius, light.volumeFog})
        out.u8(field);
    for (const bool flag : {light.specialLit, light.actorShadows, light.corona, light.lensFlare}) out.u8(flag ? 1 : 0);
    out.u8(light.strip);
    for (const float part : light.stripFrom) out.f32(part);
    for (const float part : light.stripTo) out.f32(part);
    out.f32(light.levelBrightness);
}

/// Every field of a light, so a field the reader drops or transposes shows.
void sameLight(const Light& got, const Light& want) {
    CHECK(got.exportIndex == want.exportIndex);
    CHECK(got.location == want.location);
    CHECK(got.rotation == want.rotation);
    CHECK(got.type == want.type);
    CHECK(got.effect == want.effect);
    CHECK(got.brightness == want.brightness);
    CHECK(got.hue == want.hue);
    CHECK(got.saturation == want.saturation);
    CHECK(got.radius == want.radius);
    CHECK(got.period == want.period);
    CHECK(got.phase == want.phase);
    CHECK(got.cone == want.cone);
    CHECK(got.volumeBrightness == want.volumeBrightness);
    CHECK(got.volumeRadius == want.volumeRadius);
    CHECK(got.volumeFog == want.volumeFog);
    CHECK(got.specialLit == want.specialLit);
    CHECK(got.actorShadows == want.actorShadows);
    CHECK(got.corona == want.corona);
    CHECK(got.lensFlare == want.lensFlare);
    CHECK(got.strip == want.strip);
    CHECK(got.stripFrom == want.stripFrom);
    CHECK(got.stripTo == want.stripTo);
    CHECK(got.levelBrightness == want.levelBrightness);
}

void putShape(Bytes& out, const Geometry& shape) {
    out.u32(static_cast<std::uint32_t>(shape.vertices.size()));
    for (const GeometryVertex& vertex : shape.vertices) {
        for (const float part : vertex.position) out.f32(part);
        for (const float part : vertex.normal) out.f32(part);
        out.f32(vertex.u);
        out.f32(vertex.v);
        out.u8(vertex.zone);
        out.u8(static_cast<std::uint8_t>(vertex.sway)); // UTA-0055 SS 4.4
        out.u8(vertex.swayWeight);
        out.u8(vertex.swayCell);
    }
    out.u32(static_cast<std::uint32_t>(shape.indices.size()));
    for (const std::uint32_t index : shape.indices) out.u32(index);
    out.u32(static_cast<std::uint32_t>(shape.batches.size()));
    for (const GeometryBatch& batch : shape.batches) {
        out.str(batch.material);
        out.u32(batch.polyFlags);
        out.u32(batch.firstIndex);
        out.u32(batch.indexCount);
        for (const float part : batch.panRate) out.f32(part);
    }
}

/// SS 4.2's record: the restores flag (SS 4.7), the light, the shape, then the
/// flames.
Bytes lampPayload(const std::vector<AddedLamp>& lamps) {
    Bytes out;
    out.u32(static_cast<std::uint32_t>(lamps.size()));
    for (const AddedLamp& lamp : lamps) {
        out.u8(lamp.restores ? 1 : 0);
        putLight(out, lamp.light);
        putShape(out, lamp.shape);
        out.u32(static_cast<std::uint32_t>(lamp.flames.size()));
        for (const Flame& flame : lamp.flames) {
            out.u32(flame.material);
            for (const float coordinate : flame.base) out.f32(coordinate);
            out.f32(flame.width);
            out.f32(flame.height);
            out.u32(flame.seed);
            out.i32(flame.light);
        }
    }
    return out;
}

/// A whole .utab holding `sections` in the order given.
std::vector<std::byte> fileWith(const std::vector<std::pair<std::string_view, Bytes>>& sections) {
    Bytes out;
    out.id("UTAB");
    out.u32(45); // formatVersion -- 45 since UTA-0700 kept each actor's slot
    out.u8(1);   // origin: Authored
    out.u8(0);   // kind: Map
    out.u16(0);  // reserved
    out.u32(static_cast<std::uint32_t>(sections.size()));
    std::uint64_t offset = 16 + 24 * sections.size();
    for (const auto& [id, payload] : sections) {
        out.id(id);
        out.u64(offset);
        out.u64(payload.size());
        out.u8(0); // compression
        out.u8(0);
        out.u8(0);
        out.u8(0);
        offset += payload.size();
    }
    for (const auto& section : sections) out.append(section.second);
    return out.data();
}

Bundle bundleWith(std::vector<AddedLamp> lamps) {
    Bundle bundle;
    bundle.header.origin = Origin::Authored;
    bundle.materials = materials();
    bundle.lamps = std::move(lamps);
    return bundle;
}

/// LPRB in SS 4.2's order; no sun, sky or reach entries.
Bytes lprbPayload(const LightProbes& probes) {
    Bytes out;
    out.u32(probes.spacing);
    out.u32(static_cast<std::uint32_t>(probes.probes.size()));
    for (const LightProbe& probe : probes.probes) {
        for (const std::int32_t part : probe.cell) out.i32(part);
        for (const auto& face : probe.cube)
            for (const float channel : face) out.f32(channel);
    }
    for (const auto* cubes : {&probes.added, &probes.switched}) {
        out.u32(static_cast<std::uint32_t>(cubes->size()));
        for (const auto& cube : *cubes)
            for (const auto& face : cube)
                for (const float channel : face) out.f32(channel);
    }
    for (int vector = 0; vector < 3; ++vector) out.u32(0);
    return out;
}

/// SMSK in SS 4.2's order.
Bytes smskPayload(const uta::ubundle::ShadowMask& mask) {
    Bytes out;
    out.f32(mask.texelSize);
    out.u32(mask.width);
    out.u32(mask.height);
    out.u32(static_cast<std::uint32_t>(mask.vertexChart.size()));
    for (const std::uint32_t chart : mask.vertexChart) out.u32(chart);
    out.u32(static_cast<std::uint32_t>(mask.vertexTexel.size()));
    for (const auto& texel : mask.vertexTexel) {
        out.f32(texel[0]);
        out.f32(texel[1]);
    }
    out.u32(static_cast<std::uint32_t>(mask.charts.size()));
    for (const auto& chart : mask.charts) {
        out.u32(chart.firstPair);
        out.u32(chart.pairCount);
        out.u16(chart.width);
        out.u16(chart.height);
    }
    out.u32(static_cast<std::uint32_t>(mask.pairs.size()));
    for (const auto& pair : mask.pairs) {
        out.u32(pair.light);
        out.u16(pair.x);
        out.u16(pair.y);
        out.u8(pair.moverReach);
        for (const std::uint8_t part : pair.reserved) out.u8(part);
    }
    out.u32(static_cast<std::uint32_t>(mask.texels.size()));
    for (const std::uint8_t texel : mask.texels) out.u8(texel);
    return out;
}

/// The file `bundle` names, authored section by section in `write`'s order,
/// for the sections these cases set.
std::vector<std::byte> fileOf(const Bundle& bundle) {
    std::vector<std::pair<std::string_view, Bytes>> sections = {{"MATS", matsPayload()}};
    if (bundle.geometry) {
        Bytes geom;
        putShape(geom, *bundle.geometry);
        sections.emplace_back("GEOM", geom);
    }
    if (bundle.lights) {
        Bytes lite;
        lite.u32(static_cast<std::uint32_t>(bundle.lights->size()));
        for (const Light& light : *bundle.lights) putLight(lite, light);
        sections.emplace_back("LITE", lite);
    }
    if (bundle.lightProbes) sections.emplace_back("LPRB", lprbPayload(*bundle.lightProbes));
    if (bundle.shadowMask) sections.emplace_back("SMSK", smskPayload(*bundle.shadowMask));
    if (bundle.lamps) sections.emplace_back("LAMP", lampPayload(*bundle.lamps));
    return fileWith(sections);
}

/// `read` refuses the authored file and `write` the bundle, each naming `says`.
void bothRefuse(const Bundle& bundle, std::string_view says) {
    const auto result = read(fileOf(bundle));
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().code() == ErrorCode::MalformedData);
    CHECK(result.error().message().find(says) != std::string_view::npos);

    const auto written = write(bundle);
    REQUIRE_FALSE(written.has_value());
    CHECK(written.error().code() == ErrorCode::InvalidArgument);
    CHECK(written.error().message().find(says) != std::string_view::npos);
}

/// One refusal: its name, the text of the rule that must refuse it, and the
/// change to a good lamp. Every rule's message starts "LAMP: lamp 1", so
/// `says` is the rest of it too.
struct Bad {
    std::string_view name;
    std::string_view says;
    std::function<void(AddedLamp&)> spoil;
};

/// SS 4.2's and SS 4.7's refusals of a lamp, one each, as a change to a good
/// one. A lamp with no fitting is no longer one of them (SS 4.7).
const std::vector<Bad> BAD = {
    {"a restoring record with a shape", "LAMP: lamp 1 restores a map light and has a shape or a flame",
     [](AddedLamp& lamp) {
         lamp.restores = true;
         lamp.shape = goldenShape();
         lamp.flames.clear();
     }},
    {"a restoring record with a flame", "LAMP: lamp 1 restores a map light and has a shape or a flame",
     [](AddedLamp& lamp) {
         lamp.restores = true;
         lamp.shape = {};
     }},
    {"a light in a strip", "LAMP: lamp 1's light is part of a strip", [](AddedLamp& lamp) {
         lamp.light.strip = uta::ubundle::STRIP_LEADER;
         lamp.light.stripTo = {1, 0, 0};
     }},
    {"a light LITE refuses", "LAMP: lamp 1's light's level brightness -1",
     [](AddedLamp& lamp) { lamp.light.levelBrightness = -1; }},
    {"a shape GEOM refuses", "LAMP: lamp 1's shape: GEOM: index 0 names vertex 9 of 0",
     [](AddedLamp& lamp) { lamp.shape.indices.push_back(9); }},
    {"a flame tied to a light", "LAMP: lamp 1's flame 0 names light 0, and only 0 may be named",
     [](AddedLamp& lamp) { lamp.flames.front().light = 0; }},
    {"a flame with no flame look", "LAMP: lamp 1's flame 0 names material 0, which has no flame look",
     [](AddedLamp& lamp) { lamp.flames.front().material = 0; }},
    {"a flame that is not finite", "LAMP: lamp 1's flame 0's base is not finite",
     [](AddedLamp& lamp) { lamp.flames.front().base[0] = std::numeric_limits<float>::infinity(); }},
};

} // namespace

TEST_CASE("UTA-0256 INV-3: the LAMP golden bytes decode to the lamps they encode", "[ubundle][lamp]") {
    const auto result = read(fileWith({{"MATS", matsPayload()}, {"LAMP", lampPayload(golden())}}));
    REQUIRE(result.has_value());
    REQUIRE(result->lamps.has_value());
    const std::vector<AddedLamp> want = golden();
    REQUIRE(result->lamps->size() == want.size());
    for (std::size_t i = 0; i < want.size(); ++i) {
        CAPTURE(i);
        const AddedLamp& got = (*result->lamps)[i];
        const AddedLamp& expected = want[i];
        CHECK(got.restores == expected.restores);
        sameLight(got.light, expected.light);
        REQUIRE(got.shape.vertices.size() == expected.shape.vertices.size());
        for (std::size_t v = 0; v < expected.shape.vertices.size(); ++v) {
            CAPTURE(v);
            const GeometryVertex& a = got.shape.vertices[v];
            const GeometryVertex& e = expected.shape.vertices[v];
            CHECK(a.position == e.position);
            CHECK(a.normal == e.normal);
            CHECK(a.u == e.u);
            CHECK(a.v == e.v);
            CHECK(a.zone == e.zone);
            CHECK(a.sway == e.sway);
            CHECK(a.swayWeight == e.swayWeight);
            CHECK(a.swayCell == e.swayCell);
        }
        CHECK(got.shape.indices == expected.shape.indices);
        REQUIRE(got.shape.batches.size() == expected.shape.batches.size());
        for (std::size_t b = 0; b < expected.shape.batches.size(); ++b) {
            CAPTURE(b);
            CHECK(got.shape.batches[b].material == expected.shape.batches[b].material);
            CHECK(got.shape.batches[b].polyFlags == expected.shape.batches[b].polyFlags);
            CHECK(got.shape.batches[b].firstIndex == expected.shape.batches[b].firstIndex);
            CHECK(got.shape.batches[b].indexCount == expected.shape.batches[b].indexCount);
            CHECK(got.shape.batches[b].panRate == expected.shape.batches[b].panRate);
        }
        REQUIRE(got.flames.size() == expected.flames.size());
        for (std::size_t f = 0; f < expected.flames.size(); ++f) {
            CAPTURE(f);
            CHECK(got.flames[f].material == expected.flames[f].material);
            CHECK(got.flames[f].base == expected.flames[f].base);
            CHECK(got.flames[f].width == expected.flames[f].width);
            CHECK(got.flames[f].height == expected.flames[f].height);
            CHECK(got.flames[f].seed == expected.flames[f].seed);
            CHECK(got.flames[f].light == expected.flames[f].light);
        }
    }
}

TEST_CASE("UTA-0256 INV-3: write emits MATS then LAMP as the golden bytes", "[ubundle][lamp]") {
    const auto written = write(bundleWith(golden()));
    REQUIRE(written.has_value());
    CHECK(*written == fileWith({{"MATS", matsPayload()}, {"LAMP", lampPayload(golden())}}));
}

TEST_CASE("UTA-0256 INV-3: read and write each refuse every invalid lamp", "[ubundle][lamp]") {
    for (const auto& [name, says, spoil] : BAD) {
        INFO(name);
        std::vector<AddedLamp> lamps = golden();
        spoil(lamps.back()); // the last lamp, so a check stopping early misses it

        const auto result = read(fileWith({{"MATS", matsPayload()}, {"LAMP", lampPayload(lamps)}}));
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code() == ErrorCode::MalformedData);
        CHECK(result.error().message().find(says) != std::string_view::npos);

        const auto written = write(bundleWith(lamps));
        REQUIRE_FALSE(written.has_value());
        CHECK(written.error().code() == ErrorCode::InvalidArgument);
        CHECK(written.error().message().find(says) != std::string_view::npos);
    }
}

TEST_CASE("UTA-0256 INV-3: LPRB's added cubes are counted against LAMP", "[ubundle][lamp]") {
    LightProbes probes;
    probes.spacing = 32;
    probes.probes = {LightProbe{{0, 0, 0}, {}}, LightProbe{{1, 0, 0}, {}}};

    Bundle bundle = bundleWith(golden());
    bundle.lightProbes = probes;
    bundle.lightProbes->added.resize(2);
    bundle.lightProbes->added[1][3][2] = 0.75f;
    const auto written = write(bundle);
    REQUIRE(written.has_value());
    const auto back = read(*written);
    REQUIRE(back.has_value());
    REQUIRE(back->lightProbes.has_value());
    CHECK(back->lightProbes->added == bundle.lightProbes->added);

    SECTION("one cube short is refused") {
        bundle.lightProbes->added.pop_back();
        bothRefuse(bundle, "LPRB: 1 added-lamp cubes, and LAMP's 2 adding records need 2");
    }
    SECTION("cubes with no lamp are refused") {
        bundle.lamps.reset();
        bothRefuse(bundle, "LPRB: 2 added-lamp cubes, and LAMP's 0 adding records need 0");
    }
    SECTION("a negative added value is refused") {
        bundle.lightProbes->added[1][0][0] = -1.0f;
        bothRefuse(bundle, "added-lamp cube 1's face 0 channel 0 is negative");
    }
}

TEST_CASE("UTA-0256 INV-3: an SMSK pair may name a lamp light and nothing past it", "[ubundle][lamp]") {
    // GEOM of one triangle, every vertex in chart 0; one pair per light index.
    Bundle bundle = bundleWith(golden());
    bundle.geometry = goldenShape();
    bundle.lights = std::vector<Light>{goldenLight()};
    uta::ubundle::ShadowMask mask;
    mask.texelSize = 8;
    mask.width = 2;
    mask.height = 2;
    mask.texels = {255, 255, 255, 255};
    mask.charts = {uta::ubundle::MaskChart{0, 3, 2, 2}};
    mask.vertexChart = {0, 0, 0};
    mask.vertexTexel = {{0.5f, 0.5f}, {1.5f, 0.5f}, {0.5f, 1.5f}};
    const auto allLit = [](std::uint32_t light) {
        return uta::ubundle::MaskPair{light, uta::ubundle::MASK_ALL_LIT, uta::ubundle::MASK_ALL_LIT, 0, {}};
    };
    for (std::uint32_t light = 0; light < 3; ++light) mask.pairs.push_back(allLit(light));
    bundle.shadowMask = mask;
    // LITE's one light and LAMP's two: indices 0, 1 and 2.
    const auto accepted = write(bundle);
    if (!accepted.has_value()) FAIL("refused: " << accepted.error().message());

    CHECK(*accepted == fileOf(bundle)); // so the refusal below is the one change's
    bundle.shadowMask->pairs.push_back(allLit(3));
    bundle.shadowMask->charts[0].pairCount = 4;
    bothRefuse(bundle, "names light 3, and LITE holds 1 and LAMP 2");
}

// UTA-0256 INV-10 and the bundle half of INV-12: records that restore a
// switched-off map light -- docs/specs/UTA-0256-added-lamps.md SS 4.7, SS 4.8.

namespace {

/// The golden lamps with a record restoring a map light after them.
std::vector<AddedLamp> withRestoring() {
    std::vector<AddedLamp> lamps = golden();
    AddedLamp restoring;
    restoring.light = goldenLight();
    restoring.light.exportIndex = 40;
    restoring.restores = true;
    lamps.push_back(restoring);
    return lamps;
}

} // namespace

TEST_CASE("UTA-0256 INV-10: a restoring record round-trips - and fitting-less lamps are allowed", "[ubundle][lamp]") {
    std::vector<AddedLamp> lamps = withRestoring();
    lamps[0].shape = {}; // a lamp standing at a fitting the map already has
    lamps[0].flames.clear();
    const auto written = write(bundleWith(lamps));
    if (!written.has_value()) FAIL("refused: " << written.error().message());
    CHECK(*written == fileWith({{"MATS", matsPayload()}, {"LAMP", lampPayload(lamps)}}));
    const auto back = read(*written);
    REQUIRE(back.has_value());
    REQUIRE(back->lamps.has_value());
    REQUIRE(back->lamps->size() == 3);
    CHECK_FALSE((*back->lamps)[0].restores);
    CHECK_FALSE((*back->lamps)[1].restores);
    CHECK((*back->lamps)[2].restores);
    CHECK((*back->lamps)[2].light.exportIndex == 40);
}

TEST_CASE("UTA-0256 INV-10: a record that adds after one that restores is refused", "[ubundle][lamp]") {
    std::vector<AddedLamp> lamps = withRestoring();
    std::swap(lamps[1], lamps[2]);
    const auto result = read(fileWith({{"MATS", matsPayload()}, {"LAMP", lampPayload(lamps)}}));
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error().message().find("LAMP: lamp 2 adds a lamp after a record that restores")
          != std::string_view::npos);
    CHECK_FALSE(write(bundleWith(lamps)).has_value());

    // A restores flag that is neither 0 nor 1: the first record's, after the
    // section's u32 count.
    std::vector<std::byte> good = lampPayload(golden()).data();
    good[4] = std::byte{2};
    Bytes spoilt;
    for (const std::byte part : good) spoilt.u8(static_cast<std::uint8_t>(part));
    const auto bad = read(fileWith({{"MATS", matsPayload()}, {"LAMP", spoilt}}));
    REQUIRE_FALSE(bad.has_value());
    CHECK(bad.error().message().find("restores flag") != std::string_view::npos);
}

TEST_CASE("UTA-0256 INV-10: LPRB's switched cubes are counted against LAMP's restoring records", "[ubundle][lamp]") {
    LightProbes probes;
    probes.spacing = 32;
    probes.probes = {LightProbe{{0, 0, 0}, {}}, LightProbe{{1, 0, 0}, {}}};
    Bundle bundle = bundleWith(withRestoring());
    bundle.lightProbes = probes;
    bundle.lightProbes->added.resize(2);
    bundle.lightProbes->switched.resize(2);
    // Every added and switched value distinct, so a swap of the two arrays
    // or a transposition inside a cube shows against the authored bytes.
    float next = 0.25f;
    for (auto* cubes : {&bundle.lightProbes->added, &bundle.lightProbes->switched})
        for (auto& cube : *cubes)
            for (auto& face : cube)
                for (float& channel : face) channel = next += 0.25f;
    const auto written = write(bundle);
    if (!written.has_value()) FAIL("refused: " << written.error().message());
    CHECK(*written == fileOf(bundle));
    const auto back = read(fileOf(bundle));
    REQUIRE(back.has_value());
    REQUIRE(back->lightProbes.has_value());
    CHECK(back->lightProbes->added == bundle.lightProbes->added);
    CHECK(back->lightProbes->switched == bundle.lightProbes->switched);

    SECTION("one switched cube short is refused") {
        bundle.lightProbes->switched.pop_back();
        bothRefuse(bundle, "LPRB: 1 switched-off cubes, and LAMP's 1 restoring records need 2");
    }
    SECTION("switched cubes with no restoring record are refused") {
        bundle.lamps->pop_back();
        bothRefuse(bundle, "LPRB: 2 switched-off cubes, and LAMP's 0 restoring records need 0");
    }
    SECTION("added cubes with only restoring records are refused") {
        bundle.lamps->erase(bundle.lamps->begin(), bundle.lamps->begin() + 2);
        bothRefuse(bundle, "LPRB: 2 added-lamp cubes, and LAMP's 0 adding records need 0");
        bundle.lightProbes->added.clear();
        CHECK(write(bundle).has_value());
    }
    SECTION("a negative switched value is refused") {
        bundle.lightProbes->switched[1][0][0] = -1.0f;
        bothRefuse(bundle, "switched-off cube 1's face 0 channel 0 is negative");
    }
}

TEST_CASE("UTA-0256 INV-12: the setting keeps one kind of record and renames the pairs", "[ubundle][lamp]") {
    // LITE's one light (0), LAMP's two adding records (1, 2) and one restoring
    // record (3), then the sun (4); one all-lit pair for each, in chart 0.
    Bundle bundle = bundleWith(withRestoring());
    bundle.lights = std::vector<Light>{goldenLight()};
    bundle.sun = uta::ubundle::Sun{.yaw = 0, .pitch = 8192, .hue = 0, .saturation = 0, .brightness = 100};
    uta::ubundle::ShadowMask mask;
    mask.charts = {uta::ubundle::MaskChart{0, 5, 2, 2}};
    for (std::uint32_t light = 0; light < 5; ++light)
        mask.pairs.push_back(uta::ubundle::MaskPair{light, uta::ubundle::MASK_ALL_LIT, uta::ubundle::MASK_ALL_LIT, 0, {}});
    bundle.shadowMask = mask;
    LightProbes probes;
    probes.spacing = 32;
    probes.probes = {LightProbe{{0, 0, 0}, {}}};
    probes.probes[0].cube[0][0] = 2.0f; // the map's own light, whole
    probes.added.resize(1);
    probes.added[0][0][0] = 1.0f;
    probes.switched.resize(1);
    probes.switched[0][0][0] = 4.0f;
    bundle.lightProbes = probes;

    // The fold's result, checked before any test reads it: a missing section
    // fails the case rather than crashing the run.
    const auto folded = [&bundle](bool on) {
        Bundle result = bundle;
        uta::ubundle::applyAddedLamps(result, on);
        REQUIRE(result.lights.has_value());
        REQUIRE(result.lightProbes.has_value());
        REQUIRE_FALSE(result.lightProbes->probes.empty());
        REQUIRE(result.shadowMask.has_value());
        REQUIRE_FALSE(result.shadowMask->charts.empty());
        return result;
    };
    const auto lightsOf = [](const Bundle& folded) {
        std::vector<std::uint32_t> out;
        for (const uta::ubundle::MaskPair& pair : folded.shadowMask->pairs) out.push_back(pair.light);
        return out;
    };

    SECTION("on: the adding records join and the restoring one goes") {
        const Bundle on = folded(true);
        REQUIRE(on.lights->size() == 3);
        // Each lamp's flame is tied to its own light.
        REQUIRE(on.flames.has_value());
        REQUIRE(on.flames->size() == 2);
        CHECK(on.flames->front().light == 1);
        CHECK(on.flames->back().light == 2);
        CHECK(lightsOf(on) == std::vector<std::uint32_t>{0, 1, 2, 3});
        CHECK(on.lightProbes->probes[0].cube[0][0] == 5.0f); // switched 4 + added 1
        CHECK(on.shadowMask->charts[0].pairCount == 4);
    }
    SECTION("off: the restoring record's light joins and the adding ones go") {
        const Bundle off = folded(false);
        REQUIRE(off.lights->size() == 2);
        CHECK((*off.lights)[1].exportIndex == 40);
        CHECK(lightsOf(off) == std::vector<std::uint32_t>{0, 1, 2});
        CHECK(off.lightProbes->probes[0].cube[0][0] == 2.0f); // the probes as baked
        CHECK(off.shadowMask->charts[0].pairCount == 3);
        CHECK_FALSE(off.flames.has_value());
        CHECK_FALSE(off.movers.has_value());
    }
}
