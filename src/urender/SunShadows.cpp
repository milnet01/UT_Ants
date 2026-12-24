// Movers' shadows in sunlight -- SunShadows.h.

#include "urender/SunShadows.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace uta::urender {

namespace {

using Vec = std::array<double, 3>;

/// The tile's edge kept clear of the mover, in texels: the shadow's filter
/// reads two and a half texels to each side.
constexpr double BORDER_TEXELS = 4;

/// Farther than any two points of a UT level, whose world is 65536 a side.
constexpr double PAST_THE_LEVEL = 131072;

double dot(const Vec& a, const Vec& b) noexcept { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

Vec cross(const Vec& a, const Vec& b) noexcept {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

/// The way the sun's light travels, as light.glsl's lightDirection has it.
Vec sunTravel(const std::array<std::int32_t, 3>& rotation) noexcept {
    const double pitch = rotation[0] * 2.0 * std::numbers::pi / 65536.0;
    const double yaw = rotation[1] * 2.0 * std::numbers::pi / 65536.0;
    return {std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)};
}

Vec cornerOf(const Bounds& box, int corner) noexcept {
    return {box[corner & 1][0], box[(corner >> 1) & 1][1], box[(corner >> 2) & 1][2]};
}

Vec placedBy(const gpu::Mat4& model, const Vec& p) noexcept {
    Vec out{};
    for (std::size_t row = 0; row < 3; ++row)
        out[row] = model[0 + row] * p[0] + model[4 + row] * p[1] + model[8 + row] * p[2] + model[12 + row];
    return out;
}

/// Whether `box`, or anything down the sun from it, may be in view: false only
/// where all of it lies outside one clip plane.
bool shadowMayBeSeen(const Bounds& box, const Vec& travel, const gpu::Mat4& viewProj) noexcept {
    std::array<std::array<double, 4>, 16> clip{};
    for (int k = 0; k < 16; ++k) {
        Vec p = cornerOf(box, k & 7);
        if (k >= 8)
            for (std::size_t axis = 0; axis < 3; ++axis) p[axis] += PAST_THE_LEVEL * travel[axis];
        for (std::size_t row = 0; row < 4; ++row)
            clip[static_cast<std::size_t>(k)][row] =
                viewProj[0 + row] * p[0] + viewProj[4 + row] * p[1] + viewProj[8 + row] * p[2] + viewProj[12 + row];
    }
    using Clip = std::array<double, 4>;
    const auto allOutside = [&](auto outside) { return std::ranges::all_of(clip, outside); };
    return !(allOutside([](const Clip& c) { return c[0] < -c[3]; }) || allOutside([](const Clip& c) { return c[0] > c[3]; })
             || allOutside([](const Clip& c) { return c[1] < -c[3]; }) || allOutside([](const Clip& c) { return c[1] > c[3]; })
             || allOutside([](const Clip& c) { return c[2] < 0; }) || allOutside([](const Clip& c) { return c[2] > c[3]; }));
}

double squaredDistance(const Bounds& box, const std::array<float, 3>& eye) noexcept {
    double sum = 0;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const double e = eye[axis];
        const double gap = std::max({static_cast<double>(box[0][axis]) - e, e - static_cast<double>(box[1][axis]), 0.0});
        sum += gap * gap;
    }
    return sum;
}

AtlasTile tileAt(std::uint32_t index) noexcept {
    return {index % SUN_SHADOW_GRID[0] * SUN_SHADOW_TILE, index / SUN_SHADOW_GRID[0] * SUN_SHADOW_TILE, SUN_SHADOW_TILE};
}

} // namespace

gpu::Mat4 sunViewProj(const gpu::Mat4& model, const Bounds& local,
                      const std::array<std::int32_t, 3>& sunRotation) noexcept {
    const Vec forward = sunTravel(sunRotation);
    const Vec hint = std::abs(forward[2]) > 0.99 ? Vec{1, 0, 0} : Vec{0, 0, 1};
    Vec right = cross(hint, forward);
    const double length = std::sqrt(dot(right, right));
    for (double& c : right) c /= length;
    const std::array<Vec, 3> axes{right, cross(forward, right), forward};

    std::array<double, 3> low{INFINITY, INFINITY, INFINITY}, high{-INFINITY, -INFINITY, -INFINITY};
    for (int corner = 0; corner < 8; ++corner) {
        const Vec p = placedBy(model, cornerOf(local, corner));
        for (std::size_t axis = 0; axis < 3; ++axis) {
            const double along = dot(axes[axis], p);
            low[axis] = std::min(low[axis], along);
            high[axis] = std::max(high[axis], along);
        }
    }

    gpu::Mat4 m{};
    const auto row = [&](std::size_t axis, double scale, double offset) {
        for (std::size_t column = 0; column < 3; ++column)
            m[column * 4 + axis] = static_cast<float>(axes[axis][column] * scale);
        m[12 + axis] = static_cast<float>(offset);
    };
    // A flat or edge-on mover still has a tile a unit wide.
    constexpr double FILLED = (SUN_SHADOW_TILE - 2 * BORDER_TEXELS) / SUN_SHADOW_TILE;
    for (std::size_t axis = 0; axis < 2; ++axis) {
        const double half = std::max((high[axis] - low[axis]) / 2, 0.5) / FILLED;
        row(axis, 1 / half, -(high[axis] + low[axis]) / 2 / half);
    }
    // A unit clear at each end, so no part of the mover is clipped away.
    const double range = high[2] - low[2] + 2;
    row(2, 1 / range, (1 - low[2]) / range);
    m[15] = 1.0f;
    return m;
}

void SunShadowPlanner::reset(const ubundle::Bundle& bundle, std::vector<Bounds> moverBounds) {
    movers_.assign(moverBounds.size(), {});
    sunnyCells_.clear();
    spacing_ = 0;
    if (bundle.lightProbes) {
        const ubundle::LightProbes& lattice = *bundle.lightProbes;
        spacing_ = lattice.spacing;
        for (std::size_t i = 0; i < std::min(lattice.probes.size(), lattice.sunSeen.size()); ++i)
            if (lattice.sunSeen[i] > 0) sunnyCells_.push_back(lattice.probes[i].cell);
        std::ranges::sort(sunnyCells_);
    }
    any_ = false;
    for (std::size_t i = 0; i < movers_.size(); ++i) {
        const ubundle::MoverShape& mover = (*bundle.movers)[i];
        movers_[i].local = moverBounds[i];
        movers_[i].casts = mover.still == 0 && !mover.geometry.vertices.empty();
        any_ = any_ || (movers_[i].casts && !sunnyCells_.empty() && spacing_ > 0);
    }
}

/// Whether a probe within a step of `world` sees the sun.
bool SunShadowPlanner::seesSun(const Bounds& world) const {
    std::array<std::int32_t, 3> low{}, high{};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        if (!std::isfinite(world[0][axis]) || !std::isfinite(world[1][axis])) return false;
        // Held inside i32 before the cast: a crafted mover may stand anywhere.
        const auto cell = [](double at) { return static_cast<std::int32_t>(std::clamp(at, -1e9, 1e9)); };
        low[axis] = cell(std::ceil(world[0][axis] / spacing_ - 1));
        high[axis] = cell(std::floor(world[1][axis] / spacing_ + 1));
    }
    const double columns = (static_cast<double>(high[0]) - low[0] + 1) * (static_cast<double>(high[1]) - low[1] + 1);
    if (columns > static_cast<double>(sunnyCells_.size()))
        return std::ranges::any_of(sunnyCells_, [&](const std::array<std::int32_t, 3>& cell) {
            for (std::size_t axis = 0; axis < 3; ++axis)
                if (cell[axis] < low[axis] || cell[axis] > high[axis]) return false;
            return true;
        });
    for (std::int32_t x = low[0]; x <= high[0]; ++x)
        for (std::int32_t y = low[1]; y <= high[1]; ++y) {
            const auto found = std::ranges::lower_bound(sunnyCells_, std::array<std::int32_t, 3>{x, y, low[2]});
            if (found != sunnyCells_.end() && (*found)[0] == x && (*found)[1] == y && (*found)[2] <= high[2]) return true;
        }
    return false;
}

SunShadowPlan SunShadowPlanner::plan(const ubundle::Light& sun, std::span<const gpu::Mat4> models,
                                     const gpu::Mat4& viewProj, const std::array<float, 3>& eye) {
    SunShadowPlan plan;
    if (!any_) return plan;
    const bool sunMoved = sun.rotation != sunRotation_;
    sunRotation_ = sun.rotation;
    const Vec travel = sunTravel(sun.rotation);

    std::vector<std::pair<double, std::size_t>> wanted; // squared distance, mover
    for (std::size_t i = 0; i < movers_.size() && i + 1 < models.size(); ++i) {
        Mover& mover = movers_[i];
        if (!mover.casts) continue;
        if (!mover.placed || sunMoved || mover.model != models[i + 1]) {
            mover.placed = true;
            mover.drawn = false;
            mover.model = models[i + 1];
            mover.world = worldBox(mover.local, mover.model);
            mover.sunlit = seesSun(mover.world);
            if (mover.sunlit) mover.viewProj = sunViewProj(mover.model, mover.local, sun.rotation);
        }
        if (mover.sunlit && shadowMayBeSeen(mover.world, travel, viewProj))
            wanted.emplace_back(squaredDistance(mover.world, eye), i);
    }
    const std::size_t kept = std::min<std::size_t>(wanted.size(), SUN_SHADOW_CASTERS);
    std::ranges::partial_sort(wanted, wanted.begin() + static_cast<std::ptrdiff_t>(kept));
    wanted.resize(kept);

    // A tile stays with its mover while no other needs it, so turning away
    // from a still mover and back draws nothing.
    std::array<std::size_t, SUN_SHADOW_CASTERS> holder{};
    holder.fill(movers_.size());
    for (std::size_t i = 0; i < movers_.size(); ++i)
        if (movers_[i].tile != NO_TILE) holder[movers_[i].tile] = i;
    const auto isWanted = [&](std::size_t mover) {
        return std::ranges::any_of(wanted, [&](const auto& entry) { return entry.second == mover; });
    };
    for (const auto& [distance, i] : wanted) {
        Mover& mover = movers_[i];
        if (mover.tile == NO_TILE) {
            // An empty tile first, then one whose mover is not wanted. One is
            // always found: there are as many tiles as movers are ever wanted.
            auto free = std::ranges::find(holder, movers_.size());
            if (free == holder.end()) free = std::ranges::find_if(holder, [&](std::size_t h) { return !isWanted(h); });
            if (*free < movers_.size()) movers_[*free].tile = NO_TILE;
            *free = i;
            mover.tile = static_cast<std::uint32_t>(free - holder.begin());
            mover.drawn = false;
        }
        const AtlasTile tile = tileAt(mover.tile);
        if (!mover.drawn) plan.draws.push_back({static_cast<std::uint32_t>(plan.faces.size()), tile, static_cast<std::uint32_t>(i + 1)});
        mover.drawn = true;
        constexpr float ACROSS = 1.0f / static_cast<float>(SUN_SHADOW_GRID[0]), DOWN = 1.0f / static_cast<float>(SUN_SHADOW_GRID[1]);
        plan.faces.push_back({mover.viewProj,
                              {static_cast<float>(mover.tile % SUN_SHADOW_GRID[0]) * ACROSS,
                               static_cast<float>(mover.tile / SUN_SHADOW_GRID[0]) * DOWN, ACROSS, DOWN}});
    }
    return plan;
}

} // namespace uta::urender
