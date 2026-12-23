// Shadow maps -- Shadows.h.

#include "urender/Shadows.h"

#include "urender/Placement.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

namespace uta::urender {

namespace {

/// The widest a spotlight's shadow frustum opens. A cone byte near 255 asks for
/// nearly a hemisphere, which a single perspective tile cannot hold.
constexpr double WIDEST_SPOT_DEGREES = 170.0;

/// Where a light's shadow is cast from -- UTA-0162 SS 4.5: a strip leader's
/// segment's midpoint, any other light's location.
std::array<float, 3> centreOf(const ubundle::Light& light) noexcept {
    if (light.strip != ubundle::STRIP_LEADER) return light.location;
    return {(light.stripFrom[0] + light.stripTo[0]) * 0.5f, (light.stripFrom[1] + light.stripTo[1]) * 0.5f,
            (light.stripFrom[2] + light.stripTo[2]) * 0.5f};
}

/// How far a light's shadow reaches from centreOf: its radius, plus half a
/// strip leader's length.
double reachOf(const ubundle::Light& light) noexcept {
    if (light.strip != ubundle::STRIP_LEADER) return ubundle::worldLightRadius(light.radius);
    double squared = 0;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const double d = static_cast<double>(light.stripTo[axis]) - light.stripFrom[axis];
        squared += d * d;
    }
    return ubundle::worldLightRadius(light.radius) + std::sqrt(squared) / 2;
}

std::uint32_t levelOf(std::uint32_t size) noexcept {
    return static_cast<std::uint32_t>(std::countr_zero(LARGEST_SHADOW_TILE) - std::countr_zero(size));
}

using Vec = std::array<double, 3>;

Vec cross(const Vec& a, const Vec& b) noexcept {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

Vec normalised(const Vec& v) noexcept {
    const double length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return {v[0] / length, v[1] / length, v[2] / length};
}

/// A view looking from `eye` along `forwardIn`, as viewOf's: +X right, +Y up,
/// +Z forward. `upHint` need only not be parallel to `forwardIn`.
gpu::Mat4 lookAlong(const std::array<float, 3>& eye, const Vec& forwardIn, const Vec& upHint) noexcept {
    const Vec forward = normalised(forwardIn);
    const Vec right = normalised(cross(upHint, forward));
    const Vec up = cross(forward, right);
    gpu::Mat4 m{};
    for (int column = 0; column < 3; ++column) {
        m[column * 4 + 0] = static_cast<float>(right[column]);
        m[column * 4 + 1] = static_cast<float>(up[column]);
        m[column * 4 + 2] = static_cast<float>(forward[column]);
    }
    const auto dot = [&](const Vec& v) { return v[0] * eye[0] + v[1] * eye[1] + v[2] * eye[2]; };
    m[12] = static_cast<float>(-dot(right));
    m[13] = static_cast<float>(-dot(up));
    m[14] = static_cast<float>(-dot(forward));
    m[15] = 1.0f;
    return m;
}

bool boxReaches(const std::array<std::array<float, 3>, 2>& box, const std::array<float, 3>& centre,
                double radius) noexcept {
    double gap = 0;
    for (int axis = 0; axis < 3; ++axis) {
        const double nearest = std::clamp(static_cast<double>(centre[axis]), static_cast<double>(box[0][axis]),
                                          static_cast<double>(box[1][axis]));
        gap += (nearest - centre[axis]) * (nearest - centre[axis]);
    }
    return gap < radius * radius;
}

/// Whether a mover that moved -- `moved` holds its box before and after --
/// reaches `light`, so the light's tiles must be drawn again.
bool movedMoverReaches(const std::vector<std::array<std::array<float, 3>, 2>>& moved,
                       const ubundle::Light& light) noexcept {
    return std::ranges::any_of(moved, [&](const auto& box) { return boxReaches(box, centreOf(light), reachOf(light)); });
}

/// UTA-0658: whether a moved mover's box, before or after, can land in the
/// face drawn with `viewProj`. A face it misses both times keeps its depth:
/// recordShadowTiles leaves out of a face whatever shadowFaceMaySee rules out.
bool movedMoverSeenBy(const std::vector<std::array<std::array<float, 3>, 2>>& moved, const gpu::Mat4& viewProj) noexcept {
    return std::ranges::any_of(moved, [&](const auto& box) { return shadowFaceMaySee(box, viewProj); });
}

bool sameLight(const ubundle::Light& a, const ubundle::Light& b) noexcept {
    return a.location == b.location && a.rotation == b.rotation && a.radius == b.radius && a.cone == b.cone
           && a.effect == b.effect && a.strip == b.strip && a.stripFrom == b.stripFrom && a.stripTo == b.stripTo;
}

/// UTA-0443: whether a kept plan still answers for `b`: sameLight, and what else
/// shadowFacesOf reads. sameLight leaves these out because they never redraw a
/// tile by themselves.
bool samePlanInputs(const ubundle::Light& a, const ubundle::Light& b) noexcept {
    return sameLight(a, b) && a.type == b.type && a.brightness == b.brightness && a.specialLit == b.specialLit;
}

} // namespace

// -- ShadowAtlas ----------------------------------------------------------------

void ShadowAtlas::clear() {
    const std::uint32_t levels = levelOf(SMALLEST_SHADOW_TILE) + 1;
    free_.assign(levels, {});
    // Whole tiles only: a side that is not a multiple leaves its edge unused.
    // Pushed in reverse, so the lowest address is handed out first.
    const std::uint32_t tiles = size_ / LARGEST_SHADOW_TILE;
    for (std::uint32_t row = tiles; row > 0; --row)
        for (std::uint32_t column = tiles; column > 0; --column)
            free_[0].push_back(
                {(column - 1) * LARGEST_SHADOW_TILE, (row - 1) * LARGEST_SHADOW_TILE, LARGEST_SHADOW_TILE});
}

std::optional<AtlasTile> ShadowAtlas::allocate(std::uint32_t size) {
    if (size < SMALLEST_SHADOW_TILE || size > LARGEST_SHADOW_TILE || !std::has_single_bit(size)) return std::nullopt;
    const std::uint32_t wanted = levelOf(size);
    std::uint32_t level = wanted;
    // The smallest free tile at least as big as the one wanted.
    while (free_[level].empty()) {
        if (level == 0) return std::nullopt;
        --level;
    }
    AtlasTile tile = free_[level].back();
    free_[level].pop_back();
    // Halve it down to size, keeping the first quarter and freeing the other three.
    while (level < wanted) {
        const std::uint32_t half = tile.size / 2;
        ++level;
        free_[level].push_back({tile.x + half, tile.y + half, half});
        free_[level].push_back({tile.x, tile.y + half, half});
        free_[level].push_back({tile.x + half, tile.y, half});
        tile.size = half;
    }
    return tile;
}

void ShadowAtlas::release(const AtlasTile& tile) {
    free_[levelOf(tile.size)].push_back(tile);
}

// -- Lights ---------------------------------------------------------------------

bool isSpot(const ubundle::Light& light) noexcept {
    if (!ubundle::isSpotEffect(light.effect)) return false;
    // A cone wider than one tile's frustum is shadowed as a point light: past
    // WIDEST_SPOT_DEGREES the rim would be lit with no shadow at all.
    const double c = std::max(1.0 - light.cone / 256.0, 0.0);
    return 2.0 * std::acos(c) * 180.0 / std::numbers::pi <= WIDEST_SPOT_DEGREES;
}

std::uint32_t shadowFacesOf(const ubundle::Light& light) noexcept {
    // UTA-0169: brightness 0 lights nothing, so it has nothing to shadow. A fog
    // volume keeps such a light in directLights, and its tiles were wasted.
    // Nor does a spot of cone 0 -- the rule is litDirectly's (UTA-0326 SS 4.1).
    if (!ubundle::litDirectly(light)) return 0;
    // UTA-0338 SS 3: the sun has no tile here; the probes' view of it stands in,
    // and SunShadows.h shades by the movers.
    if (light.effect == ubundle::SUN_EFFECT) return 0;
    // UTA-0438 SS 3 decision 3: a special-lit light's level surfaces take its
    // baked mask, and its movers take it unshadowed.
    if (light.specialLit) return 0;
    return isSpot(light) ? 1 : 6;
}

std::uint32_t shadowTileSize(const ubundle::Light& light, double unitsPerTexel) noexcept {
    if (shadowFacesOf(light) == 0) return 0;
    // A cube face spans twice the light's reach at its far plane, so this many
    // texels put `unitsPerTexel` world units under each one.
    const double texels = 2 * reachOf(light) / unitsPerTexel;
    const auto wanted = static_cast<std::uint32_t>(std::min(std::ceil(texels), double(LARGEST_SHADOW_TILE)));
    return std::clamp(std::bit_ceil(std::max(wanted, 1u)), SMALLEST_SHADOW_TILE, LARGEST_SHADOW_TILE);
}

bool shadowFaceMaySee(const std::array<std::array<float, 3>, 2>& box, const gpu::Mat4& viewProj) noexcept {
    std::array<std::array<double, 4>, 8> clip{};
    for (int corner = 0; corner < 8; ++corner) {
        const std::array<double, 3> p{box[corner & 1][0], box[(corner >> 1) & 1][1], box[(corner >> 2) & 1][2]};
        for (int row = 0; row < 4; ++row)
            clip[corner][row] = viewProj[0 * 4 + row] * p[0] + viewProj[1 * 4 + row] * p[1]
                                + viewProj[2 * 4 + row] * p[2] + viewProj[3 * 4 + row];
    }
    // A box is convex, so all eight corners outside one plane hold all of it out.
    const auto allOutside = [&](auto outside) { return std::ranges::all_of(clip, outside); };
    using Clip = std::array<double, 4>;
    return !(allOutside([](const Clip& c) { return c[0] < -c[3]; }) || allOutside([](const Clip& c) { return c[0] > c[3]; })
             || allOutside([](const Clip& c) { return c[1] < -c[3]; }) || allOutside([](const Clip& c) { return c[1] > c[3]; })
             || allOutside([](const Clip& c) { return c[2] < 0; }) || allOutside([](const Clip& c) { return c[2] > c[3]; }));
}

std::array<std::array<float, 3>, 2> shadowFaceBounds(const gpu::Mat4& viewProj) noexcept {
    glm::dmat4 m(0.0);
    for (int column = 0; column < 4; ++column)
        for (int row = 0; row < 4; ++row) m[column][row] = viewProj[column * 4 + row];
    const glm::dmat4 inverse = glm::inverse(m);
    std::array<std::array<double, 3>, 2> box{{{INFINITY, INFINITY, INFINITY}, {-INFINITY, -INFINITY, -INFINITY}}};
    for (int corner = 0; corner < 8; ++corner) {
        const glm::dvec4 p = inverse * glm::dvec4(corner & 1 ? 1 : -1, corner & 2 ? 1 : -1, corner & 4 ? 1 : 0, 1);
        for (int axis = 0; axis < 3; ++axis) {
            box[0][axis] = std::min(box[0][axis], p[axis] / p[3]);
            box[1][axis] = std::max(box[1][axis], p[axis] / p[3]);
        }
    }
    // Loosened past the inverse's rounding, so it never leaves out what the face sees.
    std::array<std::array<float, 3>, 2> out{};
    for (int axis = 0; axis < 3; ++axis) {
        const double pad = 1 + 1e-4 * (box[1][axis] - box[0][axis]);
        out[0][axis] = static_cast<float>(box[0][axis] - pad);
        out[1][axis] = static_cast<float>(box[1][axis] + pad);
    }
    return out;
}

gpu::Mat4 shadowViewProj(const ubundle::Light& light, std::uint32_t face) noexcept {
    const double radius = reachOf(light);
    const std::array<float, 3> eye = centreOf(light);
    Camera lens;
    lens.farPlane = static_cast<float>(radius);
    lens.nearPlane = static_cast<float>(std::max(1.0, radius / 512.0));

    gpu::Mat4 view;
    if (isSpot(light)) {
        const double p = light.rotation[0] * 2.0 * std::numbers::pi / 65536.0;
        const double yaw = light.rotation[1] * 2.0 * std::numbers::pi / 65536.0;
        const Vec forward{std::cos(p) * std::cos(yaw), std::cos(p) * std::sin(yaw), std::sin(p)};
        const Vec up = std::abs(forward[2]) > 0.99 ? Vec{1, 0, 0} : Vec{0, 0, 1};
        view = lookAlong(eye, forward, up);
        // The cone's full angle: c = 1 - cone / 256 is the cosine of its half.
        const double c = std::max(1.0 - light.cone / 256.0, 0.0);
        lens.verticalFovDegrees =
            static_cast<float>(std::min(2.0 * std::acos(c) * 180.0 / std::numbers::pi, WIDEST_SPOT_DEGREES));
    } else {
        static constexpr std::array<Vec, 6> FORWARD = {{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1},
                                                        {0, 0, -1}}};
        static constexpr std::array<Vec, 6> UP = {{{0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {0, 0, 1}, {1, 0, 0},
                                                   {1, 0, 0}}};
        view = lookAlong(eye, FORWARD[face % 6], UP[face % 6]);
        lens.verticalFovDegrees = 90.0f;
    }
    return multiply(projectionOf(lens, 1, 1), view);
}

// -- ShadowPlanner --------------------------------------------------------------

namespace {

bool isNear(const std::vector<bool>& near, std::size_t i) noexcept { return i >= near.size() || near[i]; }

/// UTA-0303: the finest texel, from `detail`'s down to FINEST_SHADOW_REFINEMENT
/// times finer by halves, at which every light's tiles fit the atlas; the
/// tier's own when none does. UTA-0322: that is the rest's, and the near
/// lights then take the finest at which they fit beside the rest at it, so
/// no light is coarser than UTA-0303 alone made it. Returns {near, rest}.
std::array<double, 2> unitsPerTexelFor(const std::vector<ubundle::Light>& lights, const std::vector<bool>& near,
                                       const ShadowDetail& detail) noexcept {
    const double atlas = static_cast<double>(detail.atlasSize) * detail.atlasSize;
    const auto fits = [&](double nearTexel, double restTexel) {
        double texels = 0;
        for (std::size_t i = 0; i < lights.size(); ++i) {
            const double tile = shadowTileSize(lights[i], isNear(near, i) ? nearTexel : restTexel);
            texels += shadowFacesOf(lights[i]) * tile * tile;
        }
        return texels <= atlas;
    };
    const auto finest = [&](auto&& fitsAt) {
        for (std::uint32_t refinement = FINEST_SHADOW_REFINEMENT; refinement > 1; refinement /= 2)
            if (fitsAt(detail.unitsPerTexel / refinement)) return detail.unitsPerTexel / refinement;
        return detail.unitsPerTexel;
    };
    const double restTexel = finest([&](double t) { return fits(t, t); });
    return {finest([&](double t) { return fits(t, restTexel); }), restTexel};
}

} // namespace

void ShadowPlanner::reset() {
    held_.clear();
    atlas_.clear();
    hasPlanned_ = false;
}

ShadowPlan ShadowPlanner::plan(const std::vector<ubundle::Light>& lights,
                               const std::vector<std::array<std::array<float, 3>, 2>>& movedMoverBounds,
                               const std::vector<bool>& near) {
    if (hasPlanned_ && near == plannedNear_
        && std::ranges::equal(lights, plannedLights_, samePlanInputs)) {
        // UTA-0443: the same lights and marks give the same plan, so only the
        // redraws the full path's no-replan branch would add are added here.
        ShadowPlan plan = planned_;
        for (std::size_t i = 0; i < lights.size(); ++i) {
            const std::vector<AtlasTile>& tiles = held_[i].tiles;
            if (tiles.empty() || !movedMoverReaches(movedMoverBounds, lights[i])) continue;
            for (std::uint32_t face = 0; face < tiles.size(); ++face) {
                const auto index = static_cast<std::uint32_t>(plan.firstFace[i]) + face;
                if (movedMoverSeenBy(movedMoverBounds, plan.faces[index].viewProj)) plan.draws.push_back({index, tiles[face]});
            }
        }
        return plan;
    }

    const auto [nearUnitsPerTexel, restUnitsPerTexel] = unitsPerTexelFor(lights, near, detail_);
    std::vector<std::uint32_t> wanted(lights.size());
    for (std::size_t i = 0; i < lights.size(); ++i)
        wanted[i] = shadowTileSize(lights[i], isNear(near, i) ? nearUnitsPerTexel : restUnitsPerTexel);

    // Any light whose wanted size changed -- or a different set of lights --
    // re-admits every light, largest first, and draws all their tiles again.
    // UTA-0166: a size now reads the light alone, so over a static level this
    // is false after the first frame however the camera moves.
    bool replan = held_.size() != lights.size();
    for (std::size_t i = 0; !replan && i < lights.size(); ++i)
        replan = held_[i].size != wanted[i] || !sameLight(held_[i].light, lights[i]);

    std::vector<bool> redraw(lights.size(), false);
    if (replan) {
        atlas_.clear();
        held_.assign(lights.size(), {});
        std::vector<std::size_t> order(lights.size());
        for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return wanted[a] > wanted[b]; });
        for (const std::size_t i : order) {
            held_[i].light = lights[i];
            held_[i].size = wanted[i];
            if (wanted[i] == 0) continue;
            for (std::uint32_t face = 0; face < shadowFacesOf(lights[i]); ++face) {
                const auto tile = atlas_.allocate(wanted[i]);
                if (!tile) {
                    // Its faces are not worth half a light: none of them, and
                    // the ones already taken go back for the lights after it.
                    for (const AtlasTile& taken : held_[i].tiles) atlas_.release(taken);
                    held_[i].tiles.clear();
                    break;
                }
                held_[i].tiles.push_back(*tile);
            }
            redraw[i] = !held_[i].tiles.empty();
        }
    } else {
        for (std::size_t i = 0; i < lights.size(); ++i)
            redraw[i] = !held_[i].tiles.empty() && movedMoverReaches(movedMoverBounds, lights[i]);
    }

    ShadowPlan plan;
    plan.nearUnitsPerTexel = nearUnitsPerTexel;
    plan.restUnitsPerTexel = restUnitsPerTexel;
    plan.firstFace.assign(lights.size(), -1);
    plan.faceCount.assign(lights.size(), 0);
    for (std::size_t i = 0; i < lights.size(); ++i) {
        const Held& held = held_[i];
        if (held.tiles.empty()) {
            if (wanted[i] != 0) ++plan.unshadowed;
            continue;
        }
        plan.firstFace[i] = static_cast<std::int32_t>(plan.faces.size());
        plan.faceCount[i] = static_cast<std::uint32_t>(held.tiles.size());
        for (std::uint32_t face = 0; face < held.tiles.size(); ++face) {
            const AtlasTile& tile = held.tiles[face];
            const float scale = 1.0f / static_cast<float>(detail_.atlasSize);
            const gpu::Mat4 viewProj = shadowViewProj(lights[i], face);
            // A replan draws every face; a moved mover only the faces it can reach.
            if (redraw[i] && (replan || movedMoverSeenBy(movedMoverBounds, viewProj)))
                plan.draws.push_back({static_cast<std::uint32_t>(plan.faces.size()), tile});
            plan.faces.push_back({viewProj, {tile.x * scale, tile.y * scale, tile.size * scale, tile.size * scale}});
        }
    }
    planned_ = plan;
    planned_.draws.clear();
    plannedLights_ = lights;
    plannedNear_ = near;
    hasPlanned_ = true;
    return plan;
}

} // namespace uta::urender
