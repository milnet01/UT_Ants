// Bounced light, baked into probes --
// docs/specs/UTA-0112-baked-light-probes.md SS 4.4 to SS 4.7. LightProbes.h
// says what is baked, and why it is the same at any worker count.

#include "ubake/LightProbes.h"

#include "ubake/Actors.h"
#include "ubake/Charts.h"
#include "ubake/Geometry.h"
#include "ubake/PoolGlow.h"
#include "ubundle/Sky.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <tuple>
#include <utility>
#include <variant>

namespace uta::ubake {
namespace {

/// Probes to one job. Any size gives the same bytes; this one keeps the number
/// of jobs small.
constexpr std::size_t PROBES_PER_JOB = 64;

using Cell = std::array<std::int32_t, 3>;

Vec3 normalised(const Vec3& v) noexcept {
    const double size = length(v);
    return {v.x / size, v.y / size, v.z / size};
}

/// SS 4.7 step 2: the triangle's first vertex's normal, normalised.
Vec3 normalOf(const ubundle::Geometry& geometry, std::size_t triangle) {
    const auto& n = geometry.vertices[geometry.indices[3 * triangle]].normal;
    return normalised({n[0], n[1], n[2]});
}

/// The batch whose run of indices holds `triangle`. Batches tile `indices` in
/// order (UTA-0109 SS 4.2), so their first indices ascend.
const ubundle::GeometryBatch& batchOf(const ubundle::Geometry& geometry, std::size_t triangle) {
    const auto index = static_cast<std::uint32_t>(3 * triangle);
    const auto after = std::upper_bound(
        geometry.batches.begin(), geometry.batches.end(), index,
        [](std::uint32_t value, const ubundle::GeometryBatch& batch) { return value < batch.firstIndex; });
    return *(after - 1);
}

double component(const Vec3& v, std::size_t axis) noexcept {
    return axis == 0 ? v.x : axis == 1 ? v.y : v.z;
}

bool isFinite(const Vec3& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

/// SS 4.7's directions: the icosahedron's vertices, its faces found as the
/// triples of mutually adjacent vertices, then each edge split at its
/// normalised midpoint twice. A midpoint is the normalised sum of its edge's
/// two ends, and addition commutes, so no face order changes a value.
std::vector<Vec3> buildDirections() {
    const double phi = (1.0 + std::sqrt(5.0)) / 2.0;
    std::vector<Vec3> raw;
    for (const double s : {-1.0, 1.0})
        for (const double t : {-1.0, 1.0}) {
            raw.push_back({0, s, t * phi});
            raw.push_back({s, t * phi, 0});
            raw.push_back({t * phi, 0, s});
        }
    // Before normalising, an edge is 2 long and every other pair is farther.
    const auto adjacent = [&raw](std::size_t i, std::size_t j) {
        const Vec3 d = raw[i] - raw[j];
        return std::abs(dot(d, d) - 4.0) < 1e-9;
    };
    std::vector<std::array<std::size_t, 3>> faces;
    for (std::size_t i = 0; i < raw.size(); ++i)
        for (std::size_t j = i + 1; j < raw.size(); ++j)
            for (std::size_t k = j + 1; k < raw.size(); ++k)
                if (adjacent(i, j) && adjacent(j, k) && adjacent(i, k)) faces.push_back({i, j, k});

    std::vector<Vec3> points;
    for (const Vec3& v : raw) points.push_back(normalised(v));
    for (int split = 0; split < 2; ++split) {
        std::map<std::pair<std::size_t, std::size_t>, std::size_t> middles;
        const auto middle = [&](std::size_t a, std::size_t b) {
            const auto [it, added] = middles.try_emplace({std::min(a, b), std::max(a, b)}, points.size());
            if (added) points.push_back(normalised(points[a] + points[b]));
            return it->second;
        };
        std::vector<std::array<std::size_t, 3>> smaller;
        for (const auto& [a, b, c] : faces) {
            const std::size_t ab = middle(a, b);
            const std::size_t bc = middle(b, c);
            const std::size_t ca = middle(c, a);
            smaller.push_back({a, ab, ca});
            smaller.push_back({ab, b, bc});
            smaller.push_back({ca, bc, c});
            smaller.push_back({ab, bc, ca});
        }
        faces = std::move(smaller);
    }
    std::sort(points.begin(), points.end(), [](const Vec3& a, const Vec3& b) {
        return std::tie(a.z, a.y, a.x) < std::tie(b.z, b.y, b.x);
    });
    return points;
}

Rgb scaled(const Rgb& c, double k) noexcept { return {c.r * k, c.g * k, c.b * k}; }

/// SS 4.7 steps 1-4, its steps numbered as there. `fromSky` marks a ray
/// already sent on from the sky view (SS 4.12 item 2).
std::optional<SurfaceHit> surfaceFrom(const Vec3& p, const Vec3& w, const SurfaceRays& rays,
                                      const ubundle::Geometry& geometry, const std::optional<Vec3>& sky,
                                      bool fromSky, const std::optional<ubundle::PaintedSky>& painted) {
    const std::optional<SurfaceRays::Hit> hit = rays.first(p, w);
    if (!hit) return std::nullopt;                                         // 1
    const ubundle::GeometryBatch& batch = batchOf(geometry, hit->triangle);
    Vec3 n = normalOf(geometry, hit->triangle);                             // 2
    if (dot(w, n) >= 0) {                                                   // 3
        if ((batch.polyFlags & PF_TWO_SIDED) == 0) return std::nullopt;
        n = n * -1.0;
    }
    // 4. SS 4.12 item 2: the sky shows what the sky view sees that way, so the
    // ray carries on from there -- once; a sky the sky view itself meets is dark.
    if ((batch.polyFlags & PF_FAKE_BACKDROP) != 0) {
        // UTA-0350 SS 4.2: a sky the map only paints is met where it is painted.
        if (!sky && painted)
            return SurfaceHit{p + w * hit->t, n, &batch, false, ubundle::paintedSkyLight(*painted, {w.x, w.y, w.z})};
        if (!sky || fromSky) return std::nullopt;
        return surfaceFrom(*sky, w, rays, geometry, sky, true, painted);
    }
    return SurfaceHit{p + w * hit->t, n, &batch, fromSky, std::nullopt};
}

} // namespace

bool meetsSkyFirst(const Vec3& x, const Vec3& s, const SurfaceRays& rays, const SurfaceRays::Hole& hole) {
    return rays.firstHas(x, s, PF_FAKE_BACKDROP, hole);
}

float sunSeenFrom(const Vec3& p, const Vec3& s, const SurfaceRays& rays) {
    std::size_t seen = meetsSkyFirst(p, s, rays) ? 1 : 0;
    std::size_t cast = 1;
    const double within = detail::cosPolynomial(SUN_RADIUS); // core/Angles.h's, not the platform's cos
    for (const Vec3& w : directions()) {
        if (dot(w, s) < within) continue;
        ++cast;
        if (meetsSkyFirst(p, w, rays)) ++seen;
    }
    return static_cast<float>(static_cast<double>(seen) / static_cast<double>(cast));
}

float skySeenFrom(const Vec3& p, const SurfaceRays& rays) {
    const std::vector<Vec3>& all = directions();
    const auto seen = std::ranges::count_if(all, [&](const Vec3& w) { return meetsSkyFirst(p, w, rays); });
    return static_cast<float>(static_cast<double>(seen) / static_cast<double>(all.size()));
}

std::array<float, 6> reachFrom(const Vec3& p, const SurfaceRays& rays, double spacing) {
    static constexpr std::array<Vec3, 6> AXES{
        {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}};
    std::array<float, 6> reach{};
    for (std::size_t axis = 0; axis < AXES.size(); ++axis) {
        const std::optional<SurfaceRays::Hit> hit = rays.first(p, AXES[axis], spacing);
        reach[axis] = static_cast<float>(hit ? std::min(hit->t, spacing) : spacing);
    }
    return reach;
}

bool probeReaches(const std::array<float, 6>& reach, const Vec3& d) noexcept {
    const auto within = [&](double along, std::size_t positive) {
        return (along >= 0 ? along <= reach[positive] + PROBE_SIGHT_SLACK
                           : -along <= reach[positive + 1] + PROBE_SIGHT_SLACK);
    };
    return within(d.x, 0) && within(d.y, 2) && within(d.z, 4);
}

std::optional<SurfaceHit> surfaceAlong(const Vec3& p, const Vec3& w, const SurfaceRays& rays,
                                       const ubundle::Geometry& geometry, const std::optional<Vec3>& sky,
                                       const std::optional<ubundle::PaintedSky>& painted) {
    return surfaceFrom(p, w, rays, geometry, sky, false, painted);
}

namespace {

/// lightReaching, the sun left out where `withSun` is not set. With `cells`,
/// only the lights near `x` are asked, which sums the same (UTA-0579).
Rgb reaching(const Vec3& x, const Vec3& n, const SurfaceRays& rays, const std::vector<ubundle::Light>& lights,
             bool withSun, const LightCells* cells) {
    Rgb e;
    const auto add = [&](const ubundle::Light& light) {
        const bool sun = light.effect == ubundle::SUN_EFFECT;
        if (sun && !withSun) return;
        const Rgb lit = lightAt(light, x, n);
        // A light that puts nothing here adds nothing either way, so its
        // shadow ray is not worth casting.
        if (lit.r == 0 && lit.g == 0 && lit.b == 0) return;
        // UTA-0338 SS 4.4: the sun is seen through the sky, or not at all.
        if (sun) {
            if (!meetsSkyFirst(x + n * SHADOW_OFFSET, towardSun(light), rays)) return;
        // Toward the point the light is lit from: a strip's nearest (UTA-0162 SS 4.3).
        } else if (rays.blocked(x + n * SHADOW_OFFSET, litFrom(light, x))) {
            return;
        }
        e.r += lit.r;
        e.g += lit.g;
        e.b += lit.b;
    };
    if (cells == nullptr) {
        for (const ubundle::Light& light : lights) add(light);
    } else {
        for (const std::uint32_t index : cells->near(x)) add(lights[index]);
    }
    return e;
}

} // namespace

Rgb lightReaching(const Vec3& x, const Vec3& n, const SurfaceRays& rays,
                  const std::vector<ubundle::Light>& lights) {
    return reaching(x, n, rays, lights, true, nullptr);
}

namespace {

/// The largest number of LightCells cells along an axis.
constexpr std::int32_t LIGHT_CELLS_A_SIDE = 32;

/// How far past a light's sphere LightCells still lists it, so no rounding
/// of a distance leaves out a light that reaches.
constexpr double LIGHT_CELLS_PAD = 1.0;

} // namespace

LightCells::LightCells(const std::vector<ubundle::Light>& lights) {
    // Each light's sphere: none for one lit everywhere, or for one that lights
    // nothing (an absorbed strip light: its leader lights for it).
    struct Sphere {
        Vec3 centre{};
        double bound = 0;
    };
    std::vector<std::optional<Sphere>> spheres(lights.size());
    std::vector<bool> nowhere(lights.size(), false);
    bool any = false;
    for (std::size_t i = 0; i < lights.size(); ++i) {
        const ubundle::Light& light = lights[i];
        every_.push_back(static_cast<std::uint32_t>(i));
        if (light.effect == ubundle::SUN_EFFECT) continue;
        if (light.strip == ubundle::STRIP_ABSORBED) {
            nowhere[i] = true;
            continue;
        }
        // lightAt measures from litFrom: the location, or a leader's nearest
        // point of its segment, which lies within half the segment of its middle.
        Vec3 from{light.location[0], light.location[1], light.location[2]};
        Vec3 span{};
        if (light.strip == ubundle::STRIP_LEADER) {
            from = {light.stripFrom[0], light.stripFrom[1], light.stripFrom[2]};
            span = Vec3{light.stripTo[0], light.stripTo[1], light.stripTo[2]} - from;
        }
        const Sphere sphere{from + span * 0.5, lightRadius(light.radius) + 0.5 * length(span) + LIGHT_CELLS_PAD};
        if (!isFinite(sphere.centre) || !std::isfinite(sphere.bound)) continue;
        const Vec3 reach{sphere.bound, sphere.bound, sphere.bound};
        const Vec3 lo = sphere.centre - reach;
        const Vec3 hi = sphere.centre + reach;
        if (!any) {
            low_ = lo;
            high_ = hi;
            any = true;
        } else {
            low_ = {std::min(low_.x, lo.x), std::min(low_.y, lo.y), std::min(low_.z, lo.z)};
            high_ = {std::max(high_.x, hi.x), std::max(high_.y, hi.y), std::max(high_.z, hi.z)};
        }
        spheres[i] = sphere;
    }
    for (std::size_t i = 0; i < lights.size(); ++i)
        if (!spheres[i] && !nowhere[i]) everywhere_.push_back(static_cast<std::uint32_t>(i));
    if (!any) return;

    const Vec3 extent = high_ - low_;
    size_ = std::max({extent.x, extent.y, extent.z, 1.0}) / LIGHT_CELLS_A_SIDE;
    for (std::size_t axis = 0; axis < 3; ++axis)
        count_[axis] = std::min(LIGHT_CELLS_A_SIDE, static_cast<std::int32_t>(component(extent, axis) / size_) + 1);
    const auto cells = static_cast<std::size_t>(count_[0]) * count_[1] * count_[2];

    // Counted, then filled, each light in index order, so every cell's list ascends.
    std::vector<std::uint32_t> counts(cells + 1, 0);
    const auto visit = [&](const auto& each) {
        for (std::size_t i = 0; i < lights.size(); ++i) {
            if (nowhere[i]) continue;
            std::array<std::int32_t, 3> from{0, 0, 0};
            std::array<std::int32_t, 3> to{count_[0] - 1, count_[1] - 1, count_[2] - 1};
            if (spheres[i]) {
                const Sphere& s = *spheres[i];
                for (std::size_t axis = 0; axis < 3; ++axis) {
                    from[axis] = cellOn(axis, component(s.centre, axis) - s.bound);
                    to[axis] = cellOn(axis, component(s.centre, axis) + s.bound);
                }
            }
            for (std::int32_t z = from[2]; z <= to[2]; ++z)
                for (std::int32_t y = from[1]; y <= to[1]; ++y)
                    for (std::int32_t x = from[0]; x <= to[0]; ++x)
                        each((static_cast<std::size_t>(z) * count_[1] + y) * count_[0] + x,
                             static_cast<std::uint32_t>(i));
        }
    };
    visit([&counts](std::size_t cell, std::uint32_t) { ++counts[cell + 1]; });
    for (std::size_t c = 0; c < cells; ++c) counts[c + 1] += counts[c];
    first_ = counts;
    lights_.resize(counts[cells]);
    visit([&](std::size_t cell, std::uint32_t index) { lights_[counts[cell]++] = index; });
}

std::int32_t LightCells::cellOn(std::size_t axis, double at) const noexcept {
    const double cell = std::floor((at - component(low_, axis)) / size_);
    return static_cast<std::int32_t>(std::clamp(cell, 0.0, static_cast<double>(count_[axis] - 1)));
}

std::span<const std::uint32_t> LightCells::near(const Vec3& x) const noexcept {
    if (!isFinite(x)) return every_;
    if (first_.empty() || x.x < low_.x || x.y < low_.y || x.z < low_.z || x.x > high_.x || x.y > high_.y
        || x.z > high_.z)
        return everywhere_;
    const auto cell =
        (static_cast<std::size_t>(cellOn(2, x.z)) * count_[1] + cellOn(1, x.y)) * count_[0] + cellOn(0, x.x);
    return std::span(lights_).subspan(first_[cell], first_[cell + 1] - first_[cell]);
}

Rgb reflectanceOf(const Rgb& albedo) noexcept {
    const auto reflects = [](double albedoChannel) {
        return std::min(REFLECTANCE_SCALE * albedoChannel, ALBEDO_CAP);
    };
    return {reflects(albedo.r), reflects(albedo.g), reflects(albedo.b)};
}

namespace {

/// Whether `hit` sends its own picture in place of the light it reflects: an
/// unlit surface that glows (UTA-0161) or is met through the sky view (SS 4.12
/// item 2). sentFrom says why; bounceProbe leaves such a surface out.
bool sendsItsPicture(const ubundle::GeometryBatch& batch, const OwnLight& mine, const SurfaceHit& hit) noexcept {
    return (batch.polyFlags & PF_UNLIT) != 0 && (mine.unlitGlows || hit.viaSky);
}

} // namespace

namespace {

/// sentFrom, asking `cells`' lights where it is given (UTA-0579).
Rgb sentWith(const SurfaceHit& hit, const SurfaceRays& rays, const std::vector<ubundle::Light>& lights,
             const LightCells* cells, const AlbedoLookup& albedo, const OwnLightLookup& own) {
    // UTA-0350 SS 4.2: the painted sky sends its own light, at the scale a
    // sky's picture does (SS 4.12 item 2), and never the sun's.
    if (hit.paintedSky) {
        const std::array<float, 3>& c = *hit.paintedSky;
        return scaled(Rgb{c[0], c[1], c[2]}, REFLECTANCE_SCALE);
    }
    const ubundle::GeometryBatch& batch = *hit.batch;
    // UTA-0161: an unlit liquid -- acid, waste, lava -- shows its picture at
    // full brightness and sends that on. Other unlit surfaces do not: SS 8
    // rejects it, a map made fullbright for its look flooding its neighbours.
    // SS 4.12 item 1: a picture shown unlit scales as emission does, uncapped.
    // SS 4.12 item 2 (user, 2026-10-08): so does any unlit surface met through
    // the sky view, since a sky's picture is the light it gives. Met in the
    // level itself, SS 8's rejection stands.
    const OwnLight mine = own ? own(batch.material) : OwnLight{};
    if (sendsItsPicture(batch, mine, hit))
        return scaled(albedo(batch.material), REFLECTANCE_SCALE);

    // UTA-0338 SS 4.4: a ray sent on from the sky view never reaches the sun --
    // the sky the renderer captures from there holds no disc.
    const Rgb e = reaching(hit.at, hit.normal, rays, lights, !hit.viaSky, cells); // 5
    // 6. UTA-0253: the surface sends on the light it shows, not the light's
    // own value -- so a probe holds light as scene.frag adds it, after the power.
    // SS 4.12 item 1: at REFLECTANCE_SCALE times its stored albedo, capped.
    const Rgb k = reflectanceOf(albedo(batch.material));
    Rgb sent{k.r * shownLight(e.r), k.g * shownLight(e.g), k.b * shownLight(e.b)};
    // UTA-0161: and a glowing one adds its emission, as scene.frag adds its
    // emit map -- scaled as a picture shown unlit is, uncapped.
    const Rgb glow = scaled(mine.emission, REFLECTANCE_SCALE);
    sent.r += glow.r;
    sent.g += glow.g;
    sent.b += glow.b;
    return sent;
}

/// gatherProbe, asking `cells`' lights where it is given (UTA-0579).
std::array<Rgb, 6> gatherWith(const Vec3& p, const SurfaceRays& rays, const ubundle::Geometry& geometry,
                              const std::vector<ubundle::Light>& lights, const LightCells* cells,
                              const AlbedoLookup& albedo, const OwnLightLookup& own, const std::optional<Vec3>& sky,
                              const std::optional<ubundle::PaintedSky>& painted, const PoolGlow* pools) {
    const std::vector<Vec3>& all = directions();
    std::vector<Rgb> radiance;
    radiance.reserve(all.size());
    for (const Vec3& w : all) {
        const std::optional<SurfaceHit> hit = surfaceAlong(p, w, rays, geometry, sky, painted);
        Rgb sent = hit ? sentWith(*hit, rays, lights, cells, albedo, own) : Rgb{};
        if (pools != nullptr) { // SS 4.14: a pool's sheet stops no ray, so it adds to what is behind
            const Rgb glow = pools->along(p, w, rays, lights, cells, albedo);
            sent = {sent.r + glow.r, sent.g + glow.g, sent.b + glow.b};
        }
        radiance.push_back(sent);
    }
    return cubeOf(radiance);
}

} // namespace

Rgb sentFrom(const SurfaceHit& hit, const SurfaceRays& rays, const std::vector<ubundle::Light>& lights,
             const AlbedoLookup& albedo, const OwnLightLookup& own) {
    return sentWith(hit, rays, lights, nullptr, albedo, own);
}

std::vector<ubundle::Light> bakedLights(const std::vector<ubundle::Light>& lights,
                                        const ubundle::Placements& placements) {
    static const std::vector<ubundle::PropertyRecord> none;
    std::vector<ubundle::Light> out;
    for (const ubundle::Light& light : lights) {
        // An absorbed strip light is lit by its row's leader (UTA-0162 SS 4.3).
        if (light.type == ubundle::LT_BACKDROP_LIGHT || light.specialLit || light.strip == ubundle::STRIP_ABSORBED)
            continue;
        // UTA-0338 SS 4.4: a sun is no actor; its caller adds it by hand.
        if (light.effect == ubundle::SUN_EFFECT) continue;
        const auto found = std::lower_bound(
            placements.actors.begin(), placements.actors.end(), light.exportIndex,
            [](const ubundle::ActorPlacement& actor, std::uint32_t slot) { return actor.exportIndex < slot; });
        if (found == placements.actors.end() || found->exportIndex != light.exportIndex) continue;
        const auto& defaults = found->classIndex < placements.classes.size()
                                   ? placements.classes[found->classIndex].defaults
                                   : none;
        // UTA-0110 SS 4.6's order: the actor's own, else its class's default.
        const ubundle::PropertyRecord* const record =
            detail::resolvedRecord("bstatic", ubundle::ValueKind::Bool, found->properties, defaults);
        const bool* const isStatic = record == nullptr ? nullptr : std::get_if<bool>(&record->value);
        if (isStatic == nullptr || !*isStatic) continue;
        out.push_back(light);
    }
    return out;
}

std::optional<ProbeReach> probeReachOf(const ubundle::Placements& placements) {
    constexpr std::string_view NAVIGATION_POINT = "engine.navigationpoint";
    std::optional<ProbeReach> reach;
    for (const ubundle::ActorPlacement& actor : placements.actors) {
        if (actor.classIndex >= placements.classes.size()) continue;
        const ubundle::ActorClass& actorClass = placements.classes[actor.classIndex];
        if (!ubundle::isOrDescendsFrom(actorClass, NAVIGATION_POINT)) continue;
        // An actor with no Location of its own sits at the origin, as UT99 places it.
        const std::array<float, 3> at = detail::finiteVector("location", actor.properties, actorClass.defaults);
        const Vec3 p{at[0], at[1], at[2]};
        if (!reach) {
            reach = ProbeReach{p, p};
            continue;
        }
        reach->low = {std::min(reach->low.x, p.x), std::min(reach->low.y, p.y), std::min(reach->low.z, p.z)};
        reach->high = {std::max(reach->high.x, p.x), std::max(reach->high.y, p.y), std::max(reach->high.z, p.z)};
    }
    if (reach) {
        const double m = PROBE_REACH_MARGIN;
        reach->low = {reach->low.x - m, reach->low.y - m, reach->low.z - m};
        reach->high = {reach->high.x + m, reach->high.y + m, reach->high.z + m};
    }
    return reach;
}

std::optional<ProbeReach> levelReachOf(const upkg::Model& model) {
    const Vec3 low{model.boundsMin.x, model.boundsMin.y, model.boundsMin.z};
    const Vec3 high{model.boundsMax.x, model.boundsMax.y, model.boundsMax.z};
    if (!model.boundsValid || !isFinite(low) || !isFinite(high)) return std::nullopt;
    const auto s = static_cast<double>(PROBE_SPACING);
    return ProbeReach{{low.x - s, low.y - s, low.z - s}, {high.x + s, high.y + s, high.z + s}};
}

std::optional<Rgb> meanAlbedo(const umat::Image& rgba) noexcept {
    if (rgba.channels != 4) return std::nullopt;
    Rgb sum;
    std::size_t counted = 0;
    for (std::size_t i = 0; i + 4 <= rgba.pixels.size(); i += 4) {
        if (rgba.pixels[i + 3] == std::byte{0}) continue;
        sum.r += linearOf(static_cast<std::uint8_t>(rgba.pixels[i]));
        sum.g += linearOf(static_cast<std::uint8_t>(rgba.pixels[i + 1]));
        sum.b += linearOf(static_cast<std::uint8_t>(rgba.pixels[i + 2]));
        ++counted;
    }
    if (counted == 0) return std::nullopt;
    const auto n = static_cast<double>(counted);
    return Rgb{sum.r / n, sum.g / n, sum.b / n};
}

const std::vector<Vec3>& directions() {
    static const std::vector<Vec3> all = buildDirections();
    return all;
}

std::array<Rgb, 6> cubeOf(std::span<const Rgb> radiance) {
    const std::vector<Vec3>& all = directions();
    const std::size_t count = std::min(all.size(), radiance.size());
    std::array<Rgb, 6> faces{};
    // Faces +X, -X, +Y, -Y, +Z, -Z: axis k / 2, and its sign by k's parity.
    for (std::size_t k = 0; k < 6; ++k) {
        const double sign = k % 2 == 0 ? 1.0 : -1.0;
        Rgb sum;
        double weights = 0;
        for (std::size_t i = 0; i < count; ++i) {
            const double w = std::max(0.0, sign * component(all[i], k / 2));
            sum.r += radiance[i].r * w;
            sum.g += radiance[i].g * w;
            sum.b += radiance[i].b * w;
            weights += w;
        }
        faces[k] = {sum.r / weights, sum.g / weights, sum.b / weights};
    }
    return faces;
}

std::array<Rgb, 6> gatherProbe(const Vec3& p, const SurfaceRays& rays,
                               const ubundle::Geometry& geometry,
                               const std::vector<ubundle::Light>& lights,
                               const AlbedoLookup& albedo, const OwnLightLookup& own,
                               const std::optional<Vec3>& sky, const std::optional<ubundle::PaintedSky>& painted,
                               const PoolGlow* pools) {
    return gatherWith(p, rays, geometry, lights, nullptr, albedo, own, sky, painted, pools);
}

namespace {

/// probes.glsl's ambientCube: each axis's squared component weights the face
/// that axis's sign selects.
Rgb ambientCube(const std::array<std::array<float, 3>, 6>& faces, const Vec3& n) noexcept {
    const auto& x = faces[n.x >= 0 ? 0 : 1];
    const auto& y = faces[n.y >= 0 ? 2 : 3];
    const auto& z = faces[n.z >= 0 ? 4 : 5];
    const auto weighed = [&](std::size_t c) { return n.x * n.x * x[c] + n.y * n.y * y[c] + n.z * n.z * z[c]; };
    return {weighed(0), weighed(1), weighed(2)};
}

/// probes.glsl's indirectAt: trilinear over the eight probes of the lattice
/// cell holding `x`, a missing corner's weight shared among those present, and
/// zero with none. SS 4.13: a probe whose reach falls short of `x` is missing
/// too, unless every present one does. `lit`'s probes are ascending by z,
/// then y, then x.
Rgb indirectAt(const ubundle::LightProbes& lit, const Vec3& x, const Vec3& n) {
    if (lit.probes.empty() || lit.spacing == 0) return {};
    const auto s = static_cast<double>(lit.spacing);
    const Vec3 cell{x.x / s, x.y / s, x.z / s};
    const Vec3 base{std::floor(cell.x), std::floor(cell.y), std::floor(cell.z)};
    const Vec3 f = cell - base;
    const auto zyx = [](const ubundle::LightProbe& probe, const Cell& c) {
        return std::tie(probe.cell[2], probe.cell[1], probe.cell[0]) < std::tie(c[2], c[1], c[0]);
    };
    Rgb sum, unmasked;
    double weights = 0, unmaskedWeights = 0;
    for (int corner = 0; corner < 8; ++corner) {
        const int sx = corner & 1;
        const int sy = (corner >> 1) & 1;
        const int sz = (corner >> 2) & 1;
        const Cell at{static_cast<std::int32_t>(base.x) + sx, static_cast<std::int32_t>(base.y) + sy,
                      static_cast<std::int32_t>(base.z) + sz};
        const auto found = std::lower_bound(lit.probes.begin(), lit.probes.end(), at, zyx);
        if (found == lit.probes.end() || found->cell != at) continue;
        const double weight = (sx != 0 ? f.x : 1 - f.x) * (sy != 0 ? f.y : 1 - f.y) * (sz != 0 ? f.z : 1 - f.z);
        const Rgb c = ambientCube(found->cube, n);
        unmasked.r += weight * c.r;
        unmasked.g += weight * c.g;
        unmasked.b += weight * c.b;
        unmaskedWeights += weight;
        const auto index = static_cast<std::size_t>(found - lit.probes.begin());
        const Vec3 d = x - Vec3{at[0] * s, at[1] * s, at[2] * s};
        // SS 4.13 item 3: `lit` with no reach is the blend unmasked.
        if (index < lit.reach.size() && !probeReaches(lit.reach[index], d)) continue;
        sum.r += weight * c.r;
        sum.g += weight * c.g;
        sum.b += weight * c.b;
        weights += weight;
    }
    if (weights > 0) return {sum.r / weights, sum.g / weights, sum.b / weights};
    return unmaskedWeights > 0 ? Rgb{unmasked.r / unmaskedWeights, unmasked.g / unmaskedWeights, unmasked.b / unmaskedWeights}
                               : Rgb{};
}

} // namespace

std::array<Rgb, 6> bounceProbe(const Vec3& p, const SurfaceRays& rays, const ubundle::Geometry& geometry,
                               const ubundle::LightProbes& lit, const AlbedoLookup& albedo,
                               const OwnLightLookup& own, const std::optional<Vec3>& sky,
                               const std::optional<ubundle::PaintedSky>& painted) {
    const std::vector<Vec3>& all = directions();
    // UTA-0185: the renderer reads the probes half a spacing off the surface.
    const double off = 0.5 * static_cast<double>(lit.spacing);
    std::vector<Rgb> radiance;
    radiance.reserve(all.size());
    for (const Vec3& w : all) {
        const std::optional<SurfaceHit> hit = surfaceAlong(p, w, rays, geometry, sky, painted);
        Rgb sent;
        if (hit && !hit->paintedSky) {
            const ubundle::GeometryBatch& batch = *hit->batch;
            const OwnLight mine = own ? own(batch.material) : OwnLight{};
            if (!sendsItsPicture(batch, mine, *hit)) {
                const Rgb k = reflectanceOf(albedo(batch.material));
                const Rgb e = indirectAt(lit, hit->at + hit->normal * off, hit->normal);
                sent = {k.r * e.r, k.g * e.g, k.b * e.b};
            }
        }
        radiance.push_back(sent);
    }
    return cubeOf(radiance);
}

namespace {

/// SS 4.6 step 4's order: by z, then y, then x.
bool beforeZyx(const Cell& p, const Cell& q) {
    return std::tie(p[2], p[1], p[0]) < std::tie(q[2], q[1], q[0]);
}

/// UTA-0694: the cells found so far. Triangles over one place find the same
/// cells, so repeats are dropped as they gather, not once at the end, and what
/// is held stays near twice `limit` however many triangles there are.
class Candidates {
public:
    explicit Candidates(std::size_t limit) : limit_(limit), sortAt_(std::min(FIRST_SORT, 2 * limit)) {}

    void add(const Cell& cell) {
        cells_.push_back(cell);
        if (cells_.size() > sortAt_) sortOnce();
    }
    /// Orders the cells by beforeZyx, each once.
    void sortOnce() {
        std::sort(cells_.begin(), cells_.end(), beforeZyx);
        cells_.erase(std::unique(cells_.begin(), cells_.end()), cells_.end());
        // Doubling keeps the sorts' whole cost near one sort of every cell.
        sortAt_ = std::max(sortAt_, 2 * cells_.size());
        pastLimit_ = cells_.size() > limit_;
    }
    /// Whether the last sort left more different cells than the limit.
    [[nodiscard]] bool pastLimit() const noexcept { return pastLimit_; }
    [[nodiscard]] const std::vector<Cell>& cells() const noexcept { return cells_; }

private:
    /// Below this many cells, 12 MiB, a sort saves nothing worth its time.
    static constexpr std::size_t FIRST_SORT = std::size_t{1} << 20;

    std::vector<Cell> cells_;
    std::size_t limit_;
    std::size_t sortAt_;
    bool pastLimit_ = false;
};

/// SS 4.6 step 2 for one triangle: every lattice cell in the box `low`..`high`
/// within one spacing of its plane -- through `a`, facing `n` -- added
/// to `out`, until `out` is past its limit. UTA-0375: along the axis the plane faces most (d), it walks only
/// the cells near the plane's slab, so a sloped triangle costs its area and
/// not its box's volume. The slab is widened by a cell each side and every
/// cell still meets the distance test, so the cells are the whole box's.
void candidatesOf(const Vec3& a, const Vec3& n, const Vec3& low, const Vec3& high, Candidates& out) {
    const auto spacing = static_cast<double>(PROBE_SPACING);
    const std::size_t d = std::abs(n.x) >= std::abs(n.y) && std::abs(n.x) >= std::abs(n.z) ? 0
                          : std::abs(n.y) >= std::abs(n.z)                                ? 1
                                                                                          : 2;
    const std::size_t u = (d + 1) % 3;
    const std::size_t v = (d + 2) % 3;
    const double nd = component(n, d);
    const double offset = dot(n, a);
    // A world coordinate to the first and last cell index at or inside it.
    const auto from = [spacing](double at) { return static_cast<std::int32_t>(std::ceil(at / spacing)); };
    const auto to = [spacing](double at) { return static_cast<std::int32_t>(std::floor(at / spacing)); };
    const std::int32_t firstD = from(component(low, d));
    const std::int32_t lastD = to(component(high, d));
    for (std::int32_t cu = from(component(low, u)); cu <= to(component(high, u)); ++cu)
        for (std::int32_t cv = from(component(low, v)); cv <= to(component(high, v)); ++cv) {
            std::int32_t slabFirst = firstD;
            std::int32_t slabLast = lastD;
            if (nd != 0) {
                // The plane is n . p = offset. At this (cu, cv), with r the rest
                // of n . p - offset, a point d-units t along is within one
                // spacing of it for n_d t + r in [-spacing, spacing]: t0..t1, in
                // world units. Cells from one before to one past that span, never
                // outside the box's own (an empty range where the slab misses it).
                const double r = component(n, u) * cu * spacing + component(n, v) * cv * spacing - offset;
                const double t0 = (-spacing - r) / nd;
                const double t1 = (spacing - r) / nd;
                const double first = std::floor(std::min(t0, t1) / spacing) - 1;
                const double last = std::ceil(std::max(t0, t1) / spacing) + 1;
                if (first > slabFirst) slabFirst = static_cast<std::int32_t>(std::min<double>(first, lastD + 1.0));
                if (last < slabLast) slabLast = static_cast<std::int32_t>(std::max<double>(last, firstD - 1.0));
            }
            for (std::int32_t cd = slabFirst; cd <= slabLast; ++cd) {
                Cell candidate{};
                candidate[d] = cd;
                candidate[u] = cu;
                candidate[v] = cv;
                const Vec3 point{candidate[0] * spacing, candidate[1] * spacing, candidate[2] * spacing};
                if (std::abs(dot(n, point - a)) <= spacing) out.add(candidate);
            }
            if (out.pastLimit()) return;
        }
}

} // namespace

Result<ubundle::LightProbes> bakeLightProbes(const ubundle::Geometry& geometry,
                                             const ubundle::CollisionTree& level,
                                             const std::vector<ubundle::Light>& lights,
                                             const AlbedoLookup& albedo, JobSystem& jobs,
                                             const std::optional<ProbeReach>& reach,
                                             const OwnLightLookup& own, const std::optional<Vec3>& sky,
                                             const std::optional<ubundle::PaintedSky>& painted,
                                             std::size_t cellLimit,
                                             std::span<const ubundle::CollisionTree> filled, const PoolGlow* pools) {
    const auto spacing = static_cast<double>(PROBE_SPACING);
    const auto pointOf = [spacing](const Cell& cell) {
        return Vec3{cell[0] * spacing, cell[1] * spacing, cell[2] * spacing};
    };

    // SS 4.6 steps 1 and 2: each non-sky triangle's grown box, cut to the
    // lattice points within one spacing of its plane and inside `reach`. The
    // box is clipped before the walk, so a triangle far larger than the play
    // area costs its share of the reach and no more (UTA-0212). UTA-0375: the
    // box is clipped to PROBE_WORLD_LIMIT too, so no point is too far out.
    const double limit = PROBE_WORLD_LIMIT;
    const Vec3 reachLow = reach ? Vec3{std::fmax(reach->low.x, -limit), std::fmax(reach->low.y, -limit),
                                       std::fmax(reach->low.z, -limit)}
                                : Vec3{-limit, -limit, -limit};
    const Vec3 reachHigh = reach ? Vec3{std::fmin(reach->high.x, limit), std::fmin(reach->high.y, limit),
                                        std::fmin(reach->high.z, limit)}
                                 : Vec3{limit, limit, limit};
    const auto tooMany = [cellLimit] {
        return fail(ErrorCode::MalformedData, "light probes: the level's surfaces reach past "
                                                  + std::to_string(cellLimit) + " places for a probe");
    };
    Candidates candidates(cellLimit);
    for (const ubundle::GeometryBatch& batch : geometry.batches) {
        if ((batch.polyFlags & PF_FAKE_BACKDROP) != 0) continue;
        for (std::uint32_t i = batch.firstIndex; i + 3 <= batch.firstIndex + batch.indexCount;
             i += 3) {
            const Vec3 a = charts::positionOf(geometry, geometry.indices[i]);
            const Vec3 b = charts::positionOf(geometry, geometry.indices[i + 1]);
            const Vec3 c = charts::positionOf(geometry, geometry.indices[i + 2]);
            const Vec3 n = normalOf(geometry, i / 3);
            // A coordinate or normal that is not finite seeds no candidate.
            if (!isFinite(a) || !isFinite(b) || !isFinite(c) || !isFinite(n)) continue;
            const Vec3 low{std::max(std::min({a.x, b.x, c.x}) - spacing, reachLow.x),
                           std::max(std::min({a.y, b.y, c.y}) - spacing, reachLow.y),
                           std::max(std::min({a.z, b.z, c.z}) - spacing, reachLow.z)};
            const Vec3 high{std::min(std::max({a.x, b.x, c.x}) + spacing, reachHigh.x),
                            std::min(std::max({a.y, b.y, c.y}) + spacing, reachHigh.y),
                            std::min(std::max({a.z, b.z, c.z}) + spacing, reachHigh.z)};
            candidatesOf(a, n, low, high, candidates);
            if (candidates.pastLimit()) return tooMany();
        }
    }
    // Step 4: ordered by z, then y, then x, each once.
    candidates.sortOnce();
    if (candidates.pastLimit()) return tooMany();

    // Step 3: a candidate is a probe where the level's tree says it is empty.
    ubundle::LightProbes out;
    out.spacing = PROBE_SPACING;
    const auto open = [&](const Vec3& p) {
        return isEmpty(level, p)
               && std::ranges::all_of(filled, [&p](const ubundle::CollisionTree& solid) { return isEmpty(solid, p); });
    };
    for (const Cell& cell : candidates.cells())
        if (open(pointOf(cell))) out.probes.push_back(ubundle::LightProbe{cell, {}});

    // UTA-0338 SS 4.4: where a sun is lit, what share of it each probe sees.
    const auto sun = std::ranges::find(lights, ubundle::SUN_EFFECT, &ubundle::Light::effect);
    if (sun != lights.end()) out.sunSeen.assign(out.probes.size(), 0.0f);
    // UTA-0387 SS 4.1: where the level has a sky, what share of it each sees.
    const bool hasSky = std::ranges::any_of(geometry.batches, [](const ubundle::GeometryBatch& batch) {
        return (batch.polyFlags & PF_FAKE_BACKDROP) != 0;
    });
    if (hasSky) out.skySeen.assign(out.probes.size(), 0.0f);
    out.reach.assign(out.probes.size(), {}); // SS 4.13

    // SS 4.7: each probe gathered on its own, into its own slot.
    const SurfaceRays rays(geometry);
    const LightCells cells(lights); // UTA-0579: each hit asks only the lights near it
    const std::size_t jobCount = (out.probes.size() + PROBES_PER_JOB - 1) / PROBES_PER_JOB;
    const std::size_t threw = jobs.parallelFor(jobCount, [&](std::size_t job) {
        const std::size_t end = std::min(out.probes.size(), (job + 1) * PROBES_PER_JOB);
        for (std::size_t p = job * PROBES_PER_JOB; p < end; ++p) {
            ubundle::LightProbe& probe = out.probes[p];
            const std::array<Rgb, 6> cube = gatherWith(pointOf(probe.cell), rays, geometry, lights, &cells,
                                                       albedo, own, sky, painted, pools);
            for (std::size_t face = 0; face < 6; ++face)
                probe.cube[face] = {static_cast<float>(cube[face].r), static_cast<float>(cube[face].g),
                                    static_cast<float>(cube[face].b)};
            if (sun != lights.end()) out.sunSeen[p] = sunSeenFrom(pointOf(probe.cell), towardSun(*sun), rays);
            if (hasSky) out.skySeen[p] = skySeenFrom(pointOf(probe.cell), rays);
            out.reach[p] = reachFrom(pointOf(probe.cell), rays, static_cast<double>(PROBE_SPACING));
        }
    });
    // A partly gathered section is a wrong bundle presented as a good one.
    if (threw != 0)
        return fail(ErrorCode::Unknown,
                    "light probes: " + std::to_string(threw) + " jobs threw while gathering");

    // SS 4.7 step 7 (UTA-0254): each further bounce adds to the first what the
    // last pass's probes send on. A pass reads a copy, so no probe reads
    // another's new value, and the bytes stay the same at any worker count.
    std::vector<std::array<std::array<float, 3>, 6>> first;
    first.reserve(out.probes.size());
    for (const ubundle::LightProbe& probe : out.probes) first.push_back(probe.cube);
    for (std::size_t bounce = 1; bounce < PROBE_BOUNCES; ++bounce) {
        ubundle::LightProbes lit;
        lit.spacing = out.spacing;
        lit.probes = out.probes;
        lit.reach = out.reach; // SS 4.13 item 2: the bake's blend masks too (UTA-0400)
        const std::size_t failed = jobs.parallelFor(jobCount, [&](std::size_t job) {
            const std::size_t end = std::min(out.probes.size(), (job + 1) * PROBES_PER_JOB);
            for (std::size_t p = job * PROBES_PER_JOB; p < end; ++p) {
                const std::array<Rgb, 6> more =
                    bounceProbe(pointOf(out.probes[p].cell), rays, geometry, lit, albedo, own, sky, painted);
                for (std::size_t face = 0; face < 6; ++face)
                    out.probes[p].cube[face] = {static_cast<float>(first[p][face][0] + more[face].r),
                                                static_cast<float>(first[p][face][1] + more[face].g),
                                                static_cast<float>(first[p][face][2] + more[face].b)};
            }
        });
        if (failed != 0)
            return fail(ErrorCode::Unknown,
                        "light probes: " + std::to_string(failed) + " jobs threw while bouncing");
    }
    return out;
}

} // namespace uta::ubake
