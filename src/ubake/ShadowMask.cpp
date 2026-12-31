// The baked shadow mask -- docs/specs/UTA-0326-baked-shadow-mask.md SS 4.3
// and SS 4.4. ShadowMask.h says what is baked, and why it is the same at any
// worker count.

#include "ubake/ShadowMask.h"

#include "core/Angles.h"
#include "ubake/Charts.h"
#include "ubake/Geometry.h"
#include "ubake/Install.h"
#include "ubake/LightModel.h"
#include "ubake/LightProbes.h"
#include "ubake/StillMovers.h"
#include "ubake/SurfaceRays.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <limits>
#include <numeric>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace uta::ubake {
namespace {

using charts::Chart;

/// Charts to one job. Any size gives the same bytes; a small one leaves no
/// thread to finish a run of large charts alone (UTA-0579).
constexpr std::size_t CHARTS_PER_JOB = 4;

/// A chart of at most this many texels keeps its rays' origins between its
/// pairs; a larger one works each out again for each pair (UTA-0579), which
/// caps what a thread holds at 24 bytes a sample.
constexpr std::size_t KEPT_ORIGINS = std::size_t{1} << 16;

/// SS 4.4: a mover's box is widened by this much, in UT units, so a sine that
/// rounds differently on another compiler cannot flip a pair's mark.
constexpr double MOVER_PAD = 1;

/// SS 4.3 step 2: bakeTexels samples each texel at 2 x 2 points.
constexpr int SAMPLES_PER_TEXEL = 4;

/// SS 4.3 step 2: the lamp points one of a texel's origins looks at.
constexpr int POINTS_PER_SAMPLE = SHADOW_MASK_LAMP_POINTS / SAMPLES_PER_TEXEL;
static_assert(POINTS_PER_SAMPLE * SAMPLES_PER_TEXEL == SHADOW_MASK_LAMP_POINTS);

constexpr double INFINITE = std::numeric_limits<double>::infinity();

struct Box {
    Vec3 min{INFINITE, INFINITE, INFINITE}, max{-INFINITE, -INFINITE, -INFINITE};

    void add(const Vec3& p) noexcept {
        min = {std::min(min.x, p.x), std::min(min.y, p.y), std::min(min.z, p.z)};
        max = {std::max(max.x, p.x), std::max(max.y, p.y), std::max(max.z, p.z)};
    }
    [[nodiscard]] bool meets(const Box& o) const noexcept {
        return min.x <= o.max.x && o.min.x <= max.x && min.y <= o.max.y && o.min.y <= max.y && min.z <= o.max.z
               && o.min.z <= max.z;
    }
};

/// One light the mask pairs: a litDirectly light of LITE or of LAMP, or the sun.
struct Site {
    std::uint32_t index = 0; ///< into LITE, or past it into LAMP (UTA-0256 SS 4.2), or past both the sun's
    Vec3 from{}, span{};     ///< litFrom's segment: its location, or a leader's strip
    Vec3 centre{};
    double bound = 0;        ///< its sphere: lightRadius grown by half the strip
    double reach = 0;        ///< lightRadius, which weighs a strip's points
    bool special = false;    ///< UTA-0438 SS 4.2: it pairs with PF_SpecialLit charts only
    std::optional<Vec3> sun; ///< UTA-0338 SS 4.4: toward the sun, for the sun's site
    /// UTA-0296: its lamp's corners and points -- places for a light,
    /// directions for the sun. A strip leader has none: its strip is its size.
    std::array<Vec3, SAMPLES_PER_TEXEL> corners{};
    std::vector<Vec3> points;
};

Vec3 toVec(const std::array<float, 3>& p) noexcept { return {p[0], p[1], p[2]}; }

Site siteOf(std::uint32_t index, const ubundle::Light& light) {
    Site site;
    site.index = index;
    site.from = toVec(light.location);
    if (light.strip == ubundle::STRIP_LEADER) {
        site.from = toVec(light.stripFrom);
        site.span = toVec(light.stripTo) - site.from;
    }
    site.centre = site.from + site.span * 0.5;
    site.reach = lightRadius(light.radius);
    site.bound = site.reach + 0.5 * length(site.span);
    site.special = light.specialLit;
    return site;
}

/// UTA-0296: gives `site` its lamp, a ball about its light, each place in it
/// found by `at` from an offset in the unit ball. The corners are the
/// tetrahedron's, as far apart as four can be, so a first look that finds them
/// all seen, or none, has found no edge. The points fill the ball on a golden
/// spiral, by core's sines alone, so every compiler bakes the same ones.
template <typename At>
void giveLamp(Site& site, At&& at) {
    const double c = std::sqrt(1.0 / 3.0);
    site.corners = {at(Vec3{c, c, c}), at(Vec3{-c, -c, c}), at(Vec3{-c, c, -c}), at(Vec3{c, -c, -c})};
    constexpr std::int32_t GOLDEN_TURN = 25033; // of 65536
    for (int k = 0; k < SHADOW_MASK_LAMP_POINTS; ++k) {
        const double z = 1 - (2.0 * k + 1) / SHADOW_MASK_LAMP_POINTS;
        const double ring = std::sqrt(1 - z * z);
        // 13 is prime to the count, so each depth is used once and none
        // follows its neighbour's.
        const double depth = std::sqrt((k * 13 % SHADOW_MASK_LAMP_POINTS + 0.5) / SHADOW_MASK_LAMP_POINTS);
        site.points.push_back(at(Vec3{ring * core::cosineOf(k * GOLDEN_TURN), ring * core::sineOf(k * GOLDEN_TURN), z}
                                 * depth));
    }
}

/// UTA-0296: a light's lamp, each place pulled back to stay 1 short of the
/// first surface on its way out, so a light close to a wall is not half
/// inside it. The way starts 1 behind the light, for a light on a surface; that
/// surface's own back is looked past, or the half of the lamp in front of it
/// would shrink to the light as well (UTA-0719).
void giveLamp(Site& site, const SurfaceRays& rays, const ubundle::Geometry& geometry) {
    giveLamp(site, [&](const Vec3& offset) {
        const double far = length(offset);
        const Vec3 way = offset * (1 / far);
        const double reach = far * LAMP_SIZE;
        const auto leaves = [&](const SurfaceRays::Hit& hit) {
            const std::array<float, 3>& n = geometry.vertices[geometry.indices[3 * hit.triangle]].normal;
            return dot(way, Vec3{n[0], n[1], n[2]}) > 0;
        };
        constexpr double PAST = 0.01; // a float place on a surface may be this far off it
        double behind = 1;            // how far behind the light the ray starts
        std::optional<SurfaceRays::Hit> hit = rays.first(site.from - way, way, reach + 2);
        if (hit && hit->t < 1 + PAST && leaves(*hit)) {
            behind = -PAST;
            hit = rays.first(site.from + way * PAST, way, reach + 1);
        }
        return site.from + way * (hit ? std::clamp(hit->t - behind - 1, 0.0, reach) : reach);
    });
}

/// SS 4.3 step 2: the point `site` is lit from at `o`. LightModel.h's litFrom
/// is its twin on a Light, and light.glsl's on the GPU; all three must agree.
Vec3 litFrom(const Site& site, const Vec3& o) noexcept {
    const double ss = dot(site.span, site.span);
    if (ss == 0) return site.from;
    return site.from + site.span * std::clamp(dot(o - site.from, site.span) / ss, 0.0, 1.0);
}

/// SS 4.3 step 2: how much of `site`, a strip leader or a light with no lamp,
/// the origin `o` sees, 0 to 1. A strip leader is seen in the share of
/// SHADOW_MASK_STRIP_SAMPLES points along its segment that `o` sees, each
/// weighed by UT99's falloff from it. The first sits (`sample` + 0.5) /
/// SAMPLES_PER_TEXEL of a step in, `sample` being the texel's sample number,
/// so the samples of a texel stagger across one step
/// (UTA-0381); sampling the whole strip keeps a straight edge's shadow
/// straight. Where no point reaches `o`, the nearest point decides.
double seenShare(const Site& site, const Vec3& o, int sample, const SurfaceRays& rays,
                 const SurfaceRays::Hole& hole) {
    const Vec3 nearest = litFrom(site, o);
    if (dot(site.span, site.span) != 0) {
        double seen = 0, total = 0;
        for (int k = 0; k < SHADOW_MASK_STRIP_SAMPLES; ++k) {
            const double t = (k + (sample + 0.5) / SAMPLES_PER_TEXEL) / SHADOW_MASK_STRIP_SAMPLES;
            const Vec3 p = site.from + site.span * t;
            const double weight = falloff(length(p - o), site.reach);
            if (weight == 0) continue;
            total += weight;
            if (!rays.blocked(o, p, hole)) seen += weight;
        }
        if (total > 0) return seen / total;
    }
    return rays.blocked(o, nearest, hole) ? 0.0 : 1.0;
}

/// SS 4.4: each mover's reach -- its shape placed at its own location and at
/// each key its placement carries, as offsets from its base.
std::vector<Box> moverReaches(const ubundle::Bundle& bundle) {
    std::vector<Box> out;
    if (!bundle.movers) return out;
    for (const ubundle::MoverShape& mover : *bundle.movers) {
        if (mover.still != 0) continue; // UTA-0439 SS 4.3: it is in the charted geometry instead
        std::map<std::uint32_t, std::pair<Vec3, std::array<std::int32_t, 3>>> keys;
        if (bundle.placements)
            for (const ubundle::ActorPlacement& actor : bundle.placements->actors) {
                if (actor.exportIndex != mover.exportIndex) continue;
                for (const ubundle::PropertyRecord& record : actor.properties) {
                    const std::string name = detail::fold(record.name);
                    if (name == "keypos" && record.kind == ubundle::ValueKind::Vector)
                        keys[record.arrayIndex].first = toVec(std::get<std::array<float, 3>>(record.value));
                    else if (name == "keyrot" && record.kind == ubundle::ValueKind::Rotator)
                        keys[record.arrayIndex].second = std::get<std::array<std::int32_t, 3>>(record.value);
                }
            }
        Box box;
        const Vec3 base = toVec(mover.location);
        const auto place = [&](const Vec3& offset, const std::array<std::int32_t, 3>& turn) {
            // The map's own values, so the turn wraps as a UT rotation does
            // rather than overflowing, as Lamps.cpp's does.
            std::array<std::int32_t, 3> rotation = mover.rotation;
            for (std::size_t axis = 0; axis < 3; ++axis)
                rotation[axis] = static_cast<std::int32_t>(static_cast<std::uint32_t>(rotation[axis])
                                                           + static_cast<std::uint32_t>(turn[axis]));
            for (const ubundle::GeometryVertex& vertex : mover.geometry.vertices)
                box.add(placed(base + offset, rotation, mover.postScale, toVec(vertex.position)));
        };
        place(Vec3{0, 0, 0}, {}); // the base position, whatever key 0 holds: the mover reaches from where it stands
        for (const auto& [index, key] : keys) place(key.first, key.second);
        if (box.min.x > box.max.x) continue; // a shape with no vertex reaches nothing
        box.min = box.min - Vec3{MOVER_PAD, MOVER_PAD, MOVER_PAD};
        box.max = box.max + Vec3{MOVER_PAD, MOVER_PAD, MOVER_PAD};
        out.push_back(box);
    }
    return out;
}

/// SS 4.3's alpha rule: whether a hit on `triangle` at weights (u, v) lands on a
/// texel of its masked material's cutout below MASK_THRESHOLD.
class Holes {
public:
    Holes(const ubundle::Geometry& geometry, const Cutouts& cutouts) : geometry_(geometry) {
        cutoutOf_.assign(geometry.indices.size() / 3, nullptr);
        for (const ubundle::GeometryBatch& batch : geometry.batches) {
            if ((batch.polyFlags & PF_MASKED) == 0) continue;
            const auto found = cutouts.find(batch.material);
            if (found == cutouts.end() || found->second.width == 0 || found->second.height == 0) continue;
            for (std::uint32_t i = batch.firstIndex; i + 3 <= batch.firstIndex + batch.indexCount; i += 3)
                cutoutOf_[i / 3] = &found->second;
        }
    }

    [[nodiscard]] bool operator()(std::size_t triangle, double u, double v) const {
        const Cutout* const cutout = cutoutOf_[triangle];
        if (cutout == nullptr) return false;
        const ubundle::GeometryVertex& a = geometry_.vertices[geometry_.indices[triangle * 3]];
        const ubundle::GeometryVertex& b = geometry_.vertices[geometry_.indices[triangle * 3 + 1]];
        const ubundle::GeometryVertex& c = geometry_.vertices[geometry_.indices[triangle * 3 + 2]];
        // Pan time 0: the stored coordinates, 1.0 a repeat.
        const double s = (1 - u - v) * a.u + u * b.u + v * c.u;
        const double t = (1 - u - v) * a.v + u * b.v + v * c.v;
        const auto texel = [](double coordinate, std::uint32_t size) {
            const double wrapped = coordinate - std::floor(coordinate);
            return std::min(static_cast<std::uint32_t>(wrapped * size), size - 1);
        };
        return cutout->solid[std::size_t{texel(t, cutout->height)} * cutout->width + texel(s, cutout->width)] == 0;
    }

private:
    const ubundle::Geometry& geometry_;
    std::vector<const Cutout*> cutoutOf_;
};

/// One pair as baked: its light, its mark, and its texels unless every one is
/// 255. A pair whose every texel is 0 is never kept.
struct Baked {
    std::uint32_t light = 0;
    std::uint8_t moverReach = 0;
    std::vector<std::uint8_t> texels; ///< w * h, row-major; empty when all lit
    std::uint32_t x = 0, y = 0;       ///< where packing put it
};

/// UTA-0694: the texels one atlas has room for, shared by the jobs baking for
/// it. Counted as each pair is baked, not once a job ends, so the texels held
/// never pass the atlas's own by more than one pair a worker.
class AtlasRoom {
public:
    explicit AtlasRoom(std::uint32_t side) : side_(side), texels_(std::uint64_t{side} * side) {}

    /// Whether a rectangle of `chart`'s size can lie in the atlas at all.
    [[nodiscard]] bool holds(const Chart& chart) const noexcept { return chart.w <= side_ && chart.h <= side_; }
    /// Takes room for one pair's texels, which gives this size up where they
    /// cannot fit.
    void take(const Chart& chart) noexcept {
        const std::uint64_t mine = std::uint64_t{chart.w} * chart.h;
        if (!holds(chart) || covered_.fetch_add(mine, std::memory_order_relaxed) + mine > texels_)
            overflowed_.store(true, std::memory_order_relaxed);
    }
    [[nodiscard]] bool overflowed() const noexcept { return overflowed_.load(std::memory_order_relaxed); }

    /// The most texels any one pair held, for the test of the bound.
    void held(std::uint64_t texels) noexcept {
        std::uint64_t seen = most_.load(std::memory_order_relaxed);
        while (texels > seen && !most_.compare_exchange_weak(seen, texels, std::memory_order_relaxed)) {}
    }
    [[nodiscard]] std::uint64_t mostHeld() const noexcept { return most_.load(std::memory_order_relaxed); }

private:
    std::uint64_t side_, texels_;
    std::atomic<std::uint64_t> covered_{0}, most_{0};
    std::atomic<bool> overflowed_{false};
};

/// Whether a pair's texels came out all lit, all dark, or neither.
struct Spread {
    bool allLit = true, allDark = true;
};

/// SS 4.3 step 2: `pair`'s texels on `chart`, each the mean of four samples at
/// a quarter and three quarters of the texel, rounded to a byte. `seen(origin,
/// k, point)` is what share of the light the k-th sample's origin sees, looking
/// at `point` of its lamp, or at the whole light where that is null; where
/// `bothSides`, `origin` lies on the plane and `seen` lifts it toward the
/// light's side. The one texel loop of the sun's pairs and the lights'.
/// `origins` is each sample's, in this loop's order, or empty to work each out.
///
/// UTA-0296: a site with a lamp is looked at twice. First each sample sees one
/// corner of the lamp. A texel whose samples disagree, or that differs from a
/// neighbour, lies on a shadow's edge and is baked again from every point of
/// the lamp; so is each neighbour of a texel that then comes out between lit
/// and dark, until the whole soft edge is covered. The rest cost what a light
/// with no size does.
///
/// UTA-0694: where `kept` is false -- a chart too large for the atlas, whose
/// pair can be stored only all lit or all dark -- `texels` stays empty and the
/// walk ends at the first texel that shows the pair is neither.
template <typename Seen>
Spread bakeTexels(const Chart& chart, const charts::Outline& outline, double texelSize, bool bothSides,
                  std::span<const Vec3> origins, const Site& site, bool kept, std::vector<std::uint8_t>& texels,
                  Seen&& seen) {
    const std::size_t w = chart.w, h = chart.h;
    const bool soft = !site.points.empty();
    const auto originOf = [&](std::size_t at, int sample) {
        if (!origins.empty()) return origins[at * SAMPLES_PER_TEXEL + static_cast<std::size_t>(sample)];
        return charts::originAt(chart, outline, static_cast<double>(chart.loU + static_cast<std::uint32_t>(at % w)) + (sample < 2 ? 0.25 : 0.75),
                                static_cast<double>(chart.loV + static_cast<std::uint32_t>(at / w)) + (sample % 2 == 0 ? 0.25 : 0.75), texelSize,
                                bothSides ? 0.0 : SHADOW_MASK_LIFT);
    };
    const auto byteOf = [](double visible, int of) {
        return static_cast<std::uint8_t>(std::lround(255.0 * visible / of));
    };
    const auto firstLook = [&](std::size_t at) {
        double visible = 0;
        for (int sample = 0; sample < SAMPLES_PER_TEXEL; ++sample)
            visible += seen(originOf(at, sample), sample,
                            soft ? &site.corners[static_cast<std::size_t>(sample)] : nullptr);
        return byteOf(visible, SAMPLES_PER_TEXEL);
    };
    if (!kept) {
        Spread spread;
        for (std::size_t at = 0; at < w * h && (spread.allLit || spread.allDark); ++at) {
            const std::uint8_t value = firstLook(at);
            spread.allLit = spread.allLit && value == 255;
            spread.allDark = spread.allDark && value == 0;
        }
        return spread;
    }
    texels.resize(w * h);
    for (std::size_t at = 0; at < w * h; ++at) texels[at] = firstLook(at);

    if (soft) {
        std::vector<bool> queued(w * h, false);
        std::vector<std::size_t> edge;
        const auto queue = [&](std::size_t at) {
            if (queued[at]) return;
            queued[at] = true;
            edge.push_back(at);
        };
        const auto between = [&](std::size_t at) { return texels[at] != 0 && texels[at] != 255; };
        for (std::size_t at = 0; at < w * h; ++at) {
            if (between(at)) queue(at);
            for (const std::size_t next : {at % w + 1 < w ? at + 1 : at, at + w < w * h ? at + w : at})
                if (texels[next] != texels[at]) {
                    queue(at);
                    queue(next);
                }
        }
        for (std::size_t k = 0; k < edge.size(); ++k) {
            const std::size_t at = edge[k];
            double visible = 0;
            for (int sample = 0; sample < SAMPLES_PER_TEXEL; ++sample) {
                const Vec3 origin = originOf(at, sample);
                for (int p = 0; p < POINTS_PER_SAMPLE; ++p)
                    visible += seen(origin, sample,
                                    &site.points[static_cast<std::size_t>(sample + p * SAMPLES_PER_TEXEL)]);
            }
            texels[at] = byteOf(visible, SHADOW_MASK_LAMP_POINTS);
            if (!between(at)) continue;
            if (at % w > 0) queue(at - 1);
            if (at % w + 1 < w) queue(at + 1);
            if (at >= w) queue(at - w);
            if (at + w < w * h) queue(at + w);
        }
    }

    Spread spread;
    spread.allLit = std::ranges::all_of(texels, [](std::uint8_t v) { return v == 255; });
    spread.allDark = std::ranges::all_of(texels, [](std::uint8_t v) { return v == 0; });
    return spread;
}

/// UTA-0338 SS 4.4: the sun's pair with one chart, as any light's, its texels'
/// shares from meetsSkyFirst. None where the chart faces away from it or no texel
/// sees it. Its moverReach is 0 (SS 3).
std::optional<Baked> bakeSunPair(const Chart& chart, const charts::Outline& outline, const Site& site,
                                 const SurfaceRays& rays, const SurfaceRays::Hole& hole, double texelSize,
                                 bool bothSides, std::span<const Vec3> origins, AtlasRoom& room) {
    const Vec3 s = *site.sun;
    const double facing = dot(s, chart.n);
    if (!bothSides && facing <= 0) return std::nullopt;
    if (facing == 0) return std::nullopt; // edge-on, from either side
    Baked pair;
    pair.light = site.index;
    const Spread spread = bakeTexels(
        chart, outline, texelSize, bothSides, origins, site, room.holds(chart), pair.texels,
        [&](Vec3 origin, int, const Vec3* point) {
            if (bothSides) origin = origin + chart.n * ((facing < 0 ? -1.0 : 1.0) * SHADOW_MASK_LIFT);
            return meetsSkyFirst(origin, *point, rays, hole) ? 1.0 : 0.0;
        });
    room.held(pair.texels.size());
    if (spread.allDark) return std::nullopt;
    if (spread.allLit) pair.texels = {};
    else room.take(chart);
    return pair;
}

/// SS 4.3 and SS 4.4: every pair of one lit chart, ascending by light.
/// `bothSides`: scene.frag lights the chart from whichever side it is seen,
/// so a light on either side pairs, and its rays leave from that light's side.
/// `sunRays` holds backdrop surfaces as occluders, as meetsSkyFirst needs.
/// Stops short once `room` has overflowed, for the size is then given up.
std::vector<Baked> bakeChart(const Chart& chart, const ubundle::Geometry& geometry, const std::vector<Site>& sites,
                             const std::vector<Box>& movers, const SurfaceRays& rays, const SurfaceRays* sunRays,
                             const Holes& holes, double texelSize, bool bothSides, AtlasRoom& room) {
    std::vector<Baked> out;
    const charts::Outline outline = charts::outlineOf(chart, geometry);
    const double lowest = *std::min_element(outline.heights.begin(), outline.heights.end());
    Box polygon;
    for (std::uint32_t k = chart.first; k <= chart.last; ++k) polygon.add(charts::positionOf(geometry, k));
    const SurfaceRays::Hole hole = std::cref(holes);
    // UTA-0579: every pair's samples leave from the same origins, worked out
    // for the first pair that needs them.
    std::vector<Vec3> origins;
    const auto originsOnce = [&]() -> std::span<const Vec3> {
        if (!origins.empty() || std::size_t{chart.w} * chart.h > KEPT_ORIGINS) return origins;
        origins.reserve(std::size_t{SAMPLES_PER_TEXEL} * chart.w * chart.h);
        for (std::uint32_t j = 0; j < chart.h; ++j)
            for (std::uint32_t i = 0; i < chart.w; ++i)
                for (const double du : {0.25, 0.75})
                    for (const double dv : {0.25, 0.75})
                        origins.push_back(charts::originAt(chart, outline, static_cast<double>(chart.loU + i) + du,
                                                           static_cast<double>(chart.loV + j) + dv, texelSize,
                                                           bothSides ? 0.0 : SHADOW_MASK_LIFT));
        return origins;
    };
    for (const Site& site : sites) {
        if (room.overflowed()) break;
        // UTA-0438 SS 4.2: a PF_SpecialLit chart takes special-lit lights
        // only, and they light no other chart. The sun is not one.
        if (site.special != chart.special) continue;
        if (site.sun) {
            if (std::optional<Baked> pair =
                    bakeSunPair(chart, outline, site, *sunRays, hole, texelSize, bothSides, originsOnce(), room))
                out.push_back(std::move(*pair));
            continue;
        }
        // The sphere meets the polygon: its centre's nearest point of it.
        const Vec3 nearest = charts::originAt(chart, outline, dot(site.centre, chart.u) / texelSize,
                                              dot(site.centre, chart.v) / texelSize, texelSize, 0.0);
        if (length(site.centre - nearest) > site.bound) continue;
        // In front of the plane somewhere. UTA-0446: a light with no incidence
        // term too, as UT99's lighting build lists none behind a one-sided surface.
        if (!bothSides && dot(site.from, chart.n) <= lowest
            && dot(site.from + site.span, chart.n) <= lowest)
            continue;
        Baked pair;
        pair.light = site.index;
        const Spread spread =
            bakeTexels(chart, outline, texelSize, bothSides, originsOnce(), site, room.holds(chart), pair.texels,
                       [&](Vec3 origin, int sample, const Vec3* point) {
                           if (bothSides) {
                               const double side = dot(litFrom(site, origin) - origin, chart.n) < 0 ? -1.0 : 1.0;
                               origin = origin + chart.n * (side * SHADOW_MASK_LIFT);
                           }
                           if (point != nullptr) return rays.blocked(origin, *point, hole) ? 0.0 : 1.0;
                           return seenShare(site, origin, sample, rays, hole);
                       });
        room.held(pair.texels.size());
        if (spread.allDark) continue;
        if (spread.allLit) pair.texels = {};
        else room.take(chart);
        Box between = polygon;
        between.add(site.centre);
        for (const Box& mover : movers)
            if (mover.meets(between)) pair.moverReach = 1;
        out.push_back(std::move(pair));
    }
    return out;
}

/// What every pair is baked against, the same at every texel size.
struct Scene {
    const ubundle::Geometry& geometry;
    const std::vector<Site>& sites;
    const std::vector<Box>& movers;
    const SurfaceRays& rays;
    const SurfaceRays* sunRays;
    const Holes& holes;
    const std::vector<bool>& bothSidesAt; ///< by vertex
};

/// Every lit chart's pairs at one texel size, and the atlas they pack into.
struct Packed {
    std::vector<std::vector<Baked>> baked; ///< by lit chart
    charts::AtlasSize atlas;
    bool empty = false;      ///< no pair carries texels: every one is all lit
    bool overflowed = false; ///< UTA-0579: stopped once the texels could not fit
    std::uint64_t mostHeld = 0; ///< UTA-0694: the most texels one pair held
};

/// SS 4.3: bake each chart's pairs at `texelSize`, then shelf-pack the pairs
/// that carry texels -- tallest first, then by chart, then by light, which the
/// stable sort keeps.
Result<Packed> bakeAndPack(const std::vector<Chart*>& lit, const Scene& scene, double texelSize,
                           std::uint32_t atlasLimit, JobSystem& jobs) {
    Packed packed;
    // Each chart's pairs on their own, into their own slot. UTA-0579: the
    // largest charts are baked first, so none is left to run alone at the end;
    // the slots keep the bytes the same in any order.
    packed.baked.assign(lit.size(), {});
    std::vector<std::size_t> largestFirst(lit.size());
    std::iota(largestFirst.begin(), largestFirst.end(), std::size_t{0});
    std::stable_sort(largestFirst.begin(), largestFirst.end(), [&lit](std::size_t a, std::size_t b) {
        return std::uint64_t{lit[a]->w} * lit[a]->h > std::uint64_t{lit[b]->w} * lit[b]->h;
    });
    // UTA-0579: texels covering more than the atlas pack into it at no width,
    // so once the pairs baked so far cover that much, this size is given up.
    AtlasRoom room(atlasLimit);
    const std::size_t jobCount = (lit.size() + CHARTS_PER_JOB - 1) / CHARTS_PER_JOB;
    const std::size_t threw = jobs.parallelFor(jobCount, [&](std::size_t job) {
        const std::size_t end = std::min(lit.size(), (job + 1) * CHARTS_PER_JOB);
        for (std::size_t k = job * CHARTS_PER_JOB; k < end; ++k) {
            if (room.overflowed()) return;
            const std::size_t c = largestFirst[k];
            packed.baked[c] = bakeChart(*lit[c], scene.geometry, scene.sites, scene.movers, scene.rays, scene.sunRays,
                                        scene.holes, texelSize, scene.bothSidesAt[lit[c]->first], room);
        }
    });
    // A partly baked mask is a wrong bundle presented as a good one.
    if (threw != 0) return fail(ErrorCode::Unknown, "shadow mask: " + std::to_string(threw) + " jobs threw while baking");
    packed.mostHeld = room.mostHeld();
    if (room.overflowed()) {
        packed.overflowed = true;
        return packed;
    }

    std::vector<std::pair<const Chart*, Baked*>> order;
    std::uint64_t area = 0;
    for (std::size_t c = 0; c < lit.size(); ++c)
        for (Baked& pair : packed.baked[c])
            if (!pair.texels.empty()) {
                order.emplace_back(lit[c], &pair);
                area += std::uint64_t{lit[c]->w} * lit[c]->h;
            }
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first->h > b.first->h; });
    packed.empty = order.empty();
    packed.atlas = charts::widthFor(area, atlasLimit, packed.empty, [&order](std::uint32_t width) {
        return charts::shelve(
            order.size(), width, 0, [&order](std::size_t k) -> const Chart& { return *order[k].first; },
            [&order](std::size_t k, std::uint32_t x, std::uint32_t y) {
                order[k].second->x = x;
                order[k].second->y = y;
            });
    });
    return packed;
}

} // namespace

Result<ubundle::ShadowMask> bakeShadowMask(const ubundle::Bundle& bundle, JobSystem& jobs, const Cutouts& cutouts,
                                           const ubundle::Geometry* blockers) {
    return bakeShadowMask(bundle, jobs, SHADOW_MASK_TEXEL_SIZE, cutouts, ubundle::SHADOW_MASK_ATLAS_LIMIT,
                          nullptr, blockers);
}

Result<ubundle::ShadowMask> bakeShadowMask(const ubundle::Bundle& bundle, JobSystem& jobs, float texelSize,
                                           const Cutouts& cutouts, std::uint32_t atlasLimit,
                                           std::uint64_t* mostHeld, const ubundle::Geometry* blockers) {
    if (!bundle.geometry || !bundle.lights)
        return fail(ErrorCode::InvalidArgument, "shadow mask: the bundle has no GEOM or no LITE");
    // Coarsening doubles the texel until the level fits, which never ends on
    // a size that doubling cannot grow (UTA-0218).
    if (!(texelSize > 0.0f) || !std::isfinite(texelSize))
        return fail(ErrorCode::InvalidArgument,
                    "shadow mask: a texel size must be positive and finite, not " + std::to_string(texelSize));
    // The width doubles from FIRST_ATLAS_WIDTH, so only a power of two from
    // there stops it at the limit, and SMSK refuses a width past its own.
    if (atlasLimit < charts::FIRST_ATLAS_WIDTH || atlasLimit > ubundle::SHADOW_MASK_ATLAS_LIMIT
        || !std::has_single_bit(atlasLimit))
        return fail(ErrorCode::InvalidArgument,
                    "shadow mask: an atlas limit must be a power of two from " + std::to_string(charts::FIRST_ATLAS_WIDTH)
                        + " to " + std::to_string(ubundle::SHADOW_MASK_ATLAS_LIMIT) + ", not "
                        + std::to_string(atlasLimit));
    // UTA-0439 SS 4.3: GEOM, and each still mover after it, placed.
    const std::optional<ubundle::Geometry> charted =
        bundle.movers ? chartedGeometry(*bundle.geometry, *bundle.movers) : std::nullopt;
    const ubundle::Geometry& geometry = charted ? *charted : *bundle.geometry;
    const ubundle::Geometry& targets = blockers != nullptr ? *blockers : geometry;

    std::vector<Site> sites;
    for (std::uint32_t i = 0; i < bundle.lights->size(); ++i)
        if (ubundle::litDirectly((*bundle.lights)[i])) sites.push_back(siteOf(i, (*bundle.lights)[i]));
    // UTA-0256 SS 4.3 step 4: a lamp's light pairs as any light does, after
    // LITE's, and its fitting is in no ray set.
    if (bundle.lamps) {
        const auto first = static_cast<std::uint32_t>(bundle.lights->size());
        for (std::uint32_t k = 0; k < bundle.lamps->size(); ++k)
            if (ubundle::litDirectly((*bundle.lamps)[k].light))
                sites.push_back(siteOf(first + k, (*bundle.lamps)[k].light));
    }
    // UTA-0338 SS 4.4: the sun pairs after the lamps, seen through the sky, so
    // its rays need backdrop surfaces solid, as SMSK's own set has them not.
    std::optional<SurfaceRays> sunRays;
    if (bundle.sun) {
        Site site;
        site.index = static_cast<std::uint32_t>(ubundle::sunLightIndex(bundle));
        site.sun = towardSun(ubundle::lightOfSun(*bundle.sun));
        // UTA-0296: SUN_RADIUS is an angle, small enough to be its own tangent.
        giveLamp(site, [&](const Vec3& offset) { return *site.sun + offset * SUN_RADIUS; });
        sites.push_back(site);
        sunRays.emplace(targets);
    }
    const std::vector<Box> movers = moverReaches(bundle);
    // SS 4.3: the occluders are what the shadow pass draws, so PF_FakeBackdrop
    // lets light through as well as LIGHT_PASSES_FLAGS.
    const SurfaceRays rays(targets, LIGHT_PASSES_FLAGS | PF_FAKE_BACKDROP);
    for (Site& site : sites)
        if (!site.sun && dot(site.span, site.span) == 0) giveLamp(site, rays, targets);
    const Holes holes(targets, cutouts);

    std::vector<Chart> all = charts::chartsOf(geometry);
    std::vector<Chart*> lit;
    for (Chart& chart : all)
        if (chart.lit) lit.push_back(&chart);

    // SS 4.3: a two-sided chart is lit from both sides, but a liquid as its
    // front only (UTA-0215), as scene.frag lights them.
    std::vector<std::string_view> liquids;
    if (bundle.materials)
        for (const ubundle::MaterialRecord& material : *bundle.materials)
            if (material.liquid) liquids.push_back(material.id);
    std::vector<bool> bothSidesAt(geometry.vertices.size(), false);
    for (const ubundle::GeometryBatch& batch : geometry.batches) {
        if ((batch.polyFlags & PF_TWO_SIDED) == 0u
            || std::find(liquids.begin(), liquids.end(), batch.material) != liquids.end())
            continue;
        for (std::uint32_t i = batch.firstIndex; i < batch.firstIndex + batch.indexCount; ++i)
            bothSidesAt[geometry.indices[i]] = true;
    }

    // Coarsen the texel until the pairs pack into the atlas.
    const Scene scene{geometry, sites, movers, rays, sunRays ? &*sunRays : nullptr, holes, bothSidesAt};
    Packed packed;
    for (;;) {
        if (texelSize > SHADOW_MASK_TEXEL_CEILING)
            return fail(ErrorCode::MalformedData,
                        "shadow mask: the level does not fit a " + std::to_string(atlasLimit)
                            + "-texel atlas at " + std::to_string(SHADOW_MASK_TEXEL_CEILING) + " units a texel");
        charts::sizeCharts(all, geometry, texelSize);
        // A chart's sides are u16 on the wire.
        const bool fitsWire = std::all_of(lit.begin(), lit.end(), [](const Chart* c) {
            return c->w <= std::numeric_limits<std::uint16_t>::max() && c->h <= std::numeric_limits<std::uint16_t>::max();
        });
        if (fitsWire) {
            UTA_TRY(packed, bakeAndPack(lit, scene, texelSize, atlasLimit, jobs));
            if (mostHeld != nullptr) *mostHeld = std::max(*mostHeld, packed.mostHeld);
            // With no texels to place, any texel size fits.
            if (!packed.overflowed
                && (packed.empty || (packed.atlas.height != 0 && packed.atlas.height <= atlasLimit)))
                break;
        }
        texelSize *= 2;
    }
    const std::vector<std::vector<Baked>>& baked = packed.baked;

    ubundle::ShadowMask out;
    out.texelSize = texelSize;
    out.width = packed.atlas.width;
    // Rows to a multiple of four, as the occlusion atlas's. SMSK refuses a
    // height of 0, so a mask with nothing packed is four rows of zeros.
    out.height = static_cast<std::uint32_t>(std::max<std::uint64_t>((packed.atlas.height + 3) / 4 * 4, 4));
    out.texels.assign(std::size_t{out.width} * out.height, 0);
    out.vertexChart.assign(geometry.vertices.size(), ubundle::MASK_NO_CHART);
    out.vertexTexel.assign(geometry.vertices.size(), {0, 0});
    for (std::size_t c = 0; c < lit.size(); ++c) {
        const Chart& chart = *lit[c];
        ubundle::MaskChart record;
        record.firstPair = static_cast<std::uint32_t>(out.pairs.size());
        record.pairCount = static_cast<std::uint32_t>(baked[c].size());
        record.width = static_cast<std::uint16_t>(chart.w);
        record.height = static_cast<std::uint16_t>(chart.h);
        out.charts.push_back(record);
        for (const Baked& pair : baked[c]) {
            ubundle::MaskPair entry;
            entry.light = pair.light;
            entry.moverReach = pair.moverReach;
            if (pair.texels.empty()) {
                entry.x = entry.y = ubundle::MASK_ALL_LIT;
            } else {
                entry.x = static_cast<std::uint16_t>(pair.x);
                entry.y = static_cast<std::uint16_t>(pair.y);
                for (std::uint32_t j = 0; j < chart.h; ++j)
                    std::copy_n(pair.texels.begin() + std::ptrdiff_t{j} * chart.w, chart.w,
                                out.texels.begin() + static_cast<std::ptrdiff_t>((pair.y + j) * std::size_t{out.width} + pair.x));
            }
            out.pairs.push_back(entry);
        }
        // SS 4.2: each vertex's place in its chart's rectangle.
        for (std::uint32_t k = chart.first; k <= chart.last; ++k) {
            const Vec3 p = charts::positionOf(geometry, k);
            out.vertexChart[k] = static_cast<std::uint32_t>(c);
            out.vertexTexel[k] = {static_cast<float>(dot(p, chart.u) / texelSize - static_cast<double>(chart.loU)),
                                  static_cast<float>(dot(p, chart.v) / texelSize - static_cast<double>(chart.loV))};
        }
    }
    return out;
}

} // namespace uta::ubake
