// A round body against the level's collision -- BodyCollision.h.

#include "uworld/BodyCollision.h"

#include "core/Angles.h"
#include "uworld/CollisionMesh.h"

// Jolt.h comes before any other Jolt header, as Jolt requires.
#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Geometry/AABox.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

namespace uta::uworld {
namespace {

/// SS 4.5: UT99 units to Jolt's. A power of two, so the scaling is exact, and
/// a map's +-32768 becomes +-512, where Jolt's metre-tuned tolerances fit.
constexpr double TO_JOLT = 1.0 / 64.0;

/// SS 4.5: how much of the cylinder's rim Jolt rounds, inside its size.
constexpr double RIM = 0.5;

/// Deeper than this is overlapping; shallower is touching. Well under SKIN,
/// well over Jolt's own tolerance (1e-4 of its units, 0.0064 of ours).
constexpr double OVERLAP = 0.01;

/// The steepest a sweep may meet a surface and still back off SKIN / |d.n|:
/// past it the back-off is capped at SKIN / GRAZE, and the body
/// stops closer than SKIN to a surface it is gliding along.
constexpr double GRAZE = 1.0 / 32.0;

/// UTA-0683: a hit with |d.n| under this is a glance, the body moving more
/// along the surface than into it. Only a glance that leaves no travel is
/// cast again from SKIN back; head on, Jolt's hit is a real one.
constexpr double GLANCE = 0.5;

/// UTA-0589: how far past a body's reach a mover or blocking actor is still
/// tested. One unit, far over Jolt's own tolerance, so the box test drops
/// only what Jolt could not have met; and over SKIN, so a sweep's reach
/// holds its cast again from SKIN back.
constexpr float REACH_MARGIN = static_cast<float>(1.0 * TO_JOLT);
static_assert(REACH_MARGIN > SKIN * TO_JOLT);

/// UT99 is Z up and Jolt's cylinder Y up. A rotation, not a mirror, so a
/// triangle's front face stays its front face: (x, y, z) -> (x, z, -y).
JPH::Vec3 toJoltDirection(const Vec3& v) {
    return JPH::Vec3(static_cast<float>(v.x * TO_JOLT), static_cast<float>(v.z * TO_JOLT),
                     static_cast<float>(-v.y * TO_JOLT));
}

/// A Jolt direction back on UT99's axes, unscaled: for normals.
Vec3 fromJoltDirection(JPH::Vec3Arg v) { return {v.GetX(), -v.GetZ(), v.GetY()}; }

Vec3 unit(const Vec3& v) {
    const double l = length(v);
    return l > 0 ? v * (1.0 / l) : Vec3{};
}

Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

/// UTA-0119 SS 4.5's Y * P * R, rows by columns, for pitch, yaw and roll.
/// The sine and cosine are core/Angles.h's, never the platform's: a mover
/// turning is simulation (UTA-0017 SS 4.6). The renderer's twin is urender's
/// Placement.cpp rotationOf; uworld may not link urender (rule 4).
/// tools/ut-export's Scene.cpp rotationOf is a third copy, on the same core
/// sines as this one.
/// core::rotated (core/Angles.h) applies the same rotation to a point rather
/// than building the matrix, so its sums run in another order and its bits
/// may differ from a point multiplied by this matrix.
using Matrix = std::array<std::array<double, 3>, 3>;

Matrix rotationOf(const std::array<std::int32_t, 3>& rotation) {
    const double cp = core::cosineOf(rotation[0]), sp = core::sineOf(rotation[0]);
    const double cy = core::cosineOf(rotation[1]), sy = core::sineOf(rotation[1]);
    const double cr = core::cosineOf(rotation[2]), sr = core::sineOf(rotation[2]);
    const Matrix yaw{{{cy, -sy, 0}, {sy, cy, 0}, {0, 0, 1}}};
    const Matrix pitch{{{cp, 0, -sp}, {0, 1, 0}, {sp, 0, cp}}};
    const Matrix roll{{{1, 0, 0}, {0, cr, sr}, {0, -sr, cr}}};
    const auto times = [](const Matrix& a, const Matrix& b) {
        Matrix m{};
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                for (int k = 0; k < 3; ++k) m[r][c] += a[r][k] * b[k][c];
        return m;
    };
    return times(times(yaw, pitch), roll);
}

/// Jolt's allocator, factory and shape types, registered once a process. False
/// where the library was built with other settings than this file, which Jolt
/// itself would end the process over (UTA-0457 SS 6).
[[nodiscard]] bool startJolt() {
    if (!JPH::VerifyJoltVersionID()) return false;
    static std::once_flag once;
    std::call_once(once, [] {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    });
    return true;
}

/// A mesh shape for `mesh`, each point placed by `place`. An empty mesh, or
/// one Jolt refuses, is an error naming `what`.
template <typename Place>
Result<JPH::RefConst<JPH::Shape>> meshShape(const CollisionMesh& mesh, bool mirrored, Place place,
                                            const std::string& what) {
    if (mesh.triangles.empty()) return fail(ErrorCode::MalformedData, what + " has no surface to collide with");
    JPH::VertexList vertices;
    vertices.reserve(mesh.points.size());
    for (const Vec3& p : mesh.points) {
        const JPH::Vec3 j = toJoltDirection(place(p));
        vertices.push_back(JPH::Float3(j.GetX(), j.GetY(), j.GetZ()));
    }
    JPH::IndexedTriangleList triangles;
    triangles.reserve(mesh.triangles.size());
    for (const auto& t : mesh.triangles)
        // A mirroring scale turns a face inside out; swapping two corners
        // turns it back (UTA-0119 SS 4.5 step 3).
        triangles.push_back(mirrored ? JPH::IndexedTriangle(t[0], t[2], t[1], 0)
                                     : JPH::IndexedTriangle(t[0], t[1], t[2], 0));
    const JPH::MeshShapeSettings settings(std::move(vertices), std::move(triangles));
    const JPH::ShapeSettings::ShapeResult made = settings.Create();
    if (made.HasError())
        return fail(ErrorCode::MalformedData, what + "'s mesh was refused: " + std::string(made.GetError()));
    return JPH::RefConst<JPH::Shape>(made.Get());
}

/// The deepest overlap deeper than OVERLAP, so a body resting SKIN off a
/// surface overlaps nothing.
class OverlapCollector final : public JPH::CollideShapeCollector {
public:
    void AddHit(const JPH::CollideShapeResult& hit) override {
        if (hit.mPenetrationDepth > OVERLAP * TO_JOLT && hit.mPenetrationDepth > depth) {
            depth = hit.mPenetrationDepth;
            axis = hit.mPenetrationAxis;
        }
    }
    float depth = 0;
    JPH::Vec3 axis = JPH::Vec3::sZero();
};

/// UTA-0687: the nearest hit, and which of several met at the same moment to
/// believe. Over a seam between two pieces of one flat floor a body meets
/// both at once, one of them by its edge, and Jolt can give the edge a normal
/// leaning any way. The one met flattest, by its own face, says what is there.
class NearestCollector final : public JPH::CastShapeCollector {
public:
    /// `slack` is how close in the move two hits count as one moment.
    explicit NearestCollector(float slack) : slack_(slack) {}

    /// The target the next hits are on, and its placement.
    void enter(const JPH::Shape& target, JPH::Mat44Arg place) {
        target_ = &target;
        place_ = place;
    }

    void AddHit(const JPH::ShapeCastResult& found) override {
        const float at = found.GetEarlyOutFraction();
        const bool nearer = !had_ || at < nearest_;
        if (nearer) {
            nearest_ = at;
            // Touching at the start, Jolt orders hits by depth: no slack.
            UpdateEarlyOutFraction(std::min(GetEarlyOutFraction(), at > 0 ? at + slack_ : at));
        } else if (at > nearest_ + slack_) {
            return;
        }
        const float flat = flatness(found);
        const bool together = had_ && at > 0 && hit_.GetEarlyOutFraction() <= nearest_ + slack_;
        if (together ? flat <= flat_ + ROUNDING : !nearer) return;
        had_ = true;
        hit_ = found;
        flat_ = flat;
    }

    [[nodiscard]] bool had() const { return had_; }
    [[nodiscard]] const JPH::ShapeCastResult& hit() const { return hit_; }
    /// The first moment of any hit, which hit()'s is within the slack of.
    [[nodiscard]] float fraction() const { return std::max(0.0F, nearest_); }

private:
    /// Two hits as flat as each other but for rounding stay in Jolt's order.
    static constexpr float ROUNDING = 1e-6F;

    /// How near the normal is to that of the face met: 1 where no edge gave it.
    [[nodiscard]] float flatness(const JPH::ShapeCastResult& h) const {
        const JPH::Vec3 local = place_.InversedRotationTranslation() * h.mContactPointOn2;
        const JPH::Vec3 face = target_->GetSurfaceNormal(h.mSubShapeID2, local);
        const float axis = h.mPenetrationAxis.Length();
        return axis > 0 ? std::abs(face.Dot(h.mPenetrationAxis)) / axis : 0.0F;
    }

    JPH::ShapeCastResult hit_;
    const JPH::Shape* target_ = nullptr;
    JPH::Mat44 place_ = JPH::Mat44::sIdentity();
    float slack_;
    float nearest_ = 0;
    bool had_ = false;
    float flat_ = 0;
};

/// One mover in the world.
struct Mover {
    ubundle::CollisionTree tree;      ///< in its pivot space
    CollisionMesh mesh;               ///< the tree's
    std::array<float, 3> postScale{}; ///< its MOVR shape's
    std::array<std::int32_t, 3> rotation{};
    Matrix turn{};                    ///< rotationOf(rotation)
    Vec3 location{};
    JPH::RefConst<JPH::Shape> shape;  ///< the mesh rotated and scaled; null where it has no surface
    JPH::Mat44 place = JPH::Mat44::sIdentity(); ///< its location
    JPH::AABox bounds; ///< the shape's, placed; empty where it has none
    std::uint32_t exportIndex = 0;
};

/// A mover's mesh at `rotation`: UTA-0119 SS 4.5's postScale (Y P R q), with
/// its location left to the shape's placement. Null for a mover with no
/// surface, as the level's is (UTA-0462), or one a zero postScale flattens,
/// which Jolt is not given (UTA-0708): it blocks nothing.
Result<JPH::RefConst<JPH::Shape>> moverShape(const Mover& mover,
                                             const std::array<std::int32_t, 3>& rotation) {
    const auto& s = mover.postScale;
    if (mover.mesh.triangles.empty() || s[0] == 0 || s[1] == 0 || s[2] == 0) return JPH::RefConst<JPH::Shape>();
    const Matrix r = rotationOf(rotation);
    // r is rotationOf(rotation), not mover.turn: placeMover asks before it
    // commits the turn.
    const auto place = [&](const Vec3& q) {
        const std::array<double, 3> v{q.x, q.y, q.z};
        std::array<double, 3> out{};
        for (int row = 0; row < 3; ++row)
            out[row] = s[row] * (r[row][0] * v[0] + r[row][1] * v[1] + r[row][2] * v[2]);
        return Vec3{out[0], out[1], out[2]};
    };
    const bool mirrored = static_cast<double>(s[0]) * s[1] * s[2] < 0;
    return meshShape(mover.mesh, mirrored, place, "mover " + std::to_string(mover.exportIndex));
}

JPH::Mat44 placeAt(const Vec3& location) { return JPH::Mat44::sTranslation(toJoltDirection(location)); }

/// A shape's box where `place` puts it; empty for no shape.
JPH::AABox boundsOf(const JPH::RefConst<JPH::Shape>& shape, JPH::Mat44Arg place) {
    return shape == nullptr ? JPH::AABox() : shape->GetWorldSpaceBounds(place, JPH::Vec3::sOne());
}

/// The box a body covers moving from `from` by `delta`: its box at both
/// ends, which holds every place between, widened by REACH_MARGIN.
JPH::AABox reachOf(const JPH::Shape& body, const Vec3& from, const Vec3& delta) {
    JPH::AABox box = body.GetWorldSpaceBounds(placeAt(from), JPH::Vec3::sOne());
    box.Encapsulate(body.GetWorldSpaceBounds(placeAt(from + delta), JPH::Vec3::sOne()));
    box.ExpandBy(JPH::Vec3::sReplicate(REACH_MARGIN));
    return box;
}

/// A world point in a mover's pivot space: UTA-0119 SS 4.5's placement undone,
/// q = R^T ((p - location) / postScale). None where a postScale is 0, which
/// flattens the mover to nothing a point can be inside.
std::optional<Vec3> intoPivot(const Mover& mover, const Vec3& p) {
    const Vec3 d = p - mover.location;
    const std::array<double, 3> v{d.x, d.y, d.z};
    std::array<double, 3> scaled{};
    for (int k = 0; k < 3; ++k) {
        if (mover.postScale[k] == 0) return std::nullopt;
        scaled[k] = v[k] / mover.postScale[k];
    }
    std::array<double, 3> q{};
    for (int col = 0; col < 3; ++col)
        for (int row = 0; row < 3; ++row) q[col] += mover.turn[row][col] * scaled[row];
    return Vec3{q[0], q[1], q[2]};
}

} // namespace

/// A blocking actor's cylinder, placed (SS 4.7).
struct PlacedBlocker {
    JPH::RefConst<JPH::Shape> shape;
    JPH::Mat44 place = JPH::Mat44::sIdentity();
    JPH::AABox bounds; ///< boundsOf(shape, place)
};

/// UTA-0688: a beam the map's recipe builds, and the box round its corners,
/// which holds all of it that is solid.
struct BuiltSolid {
    ubundle::CollisionTree tree;
    Vec3 low, high;

    /// Whether the box from `a` to `b` meets this one's.
    [[nodiscard]] bool near(const Vec3& a, const Vec3& b) const {
        return a.x <= high.x && a.y <= high.y && a.z <= high.z && b.x >= low.x && b.y >= low.y && b.z >= low.z;
    }
};

struct BodyWorld::State {
    ubundle::CollisionTree levelTree;
    JPH::RefConst<JPH::Shape> level; ///< null where the level has no surface
    std::vector<BuiltSolid> built;
    JPH::RefConst<JPH::Shape> builtShape; ///< every built solid's surface, as one; null for none
    JPH::AABox builtBounds;
    std::vector<Mover> movers;
    std::vector<PlacedBlocker> blockers;

    /// Takes in every solid a recipe builds. One whose mesh is empty stops
    /// nothing, as a mover's does.
    [[nodiscard]] Result<void> addBuilds(std::span<const ubundle::CollisionTree> trees) {
        CollisionMesh all;
        for (const ubundle::CollisionTree& tree : trees) {
            const CollisionMesh mesh = collisionMesh(tree);
            if (mesh.triangles.empty()) continue;
            const auto first = static_cast<std::uint32_t>(all.points.size());
            BuiltSolid solid{tree, mesh.points[0], mesh.points[0]};
            for (const Vec3& p : mesh.points) {
                all.points.push_back(p);
                solid.low = {std::min(solid.low.x, p.x), std::min(solid.low.y, p.y), std::min(solid.low.z, p.z)};
                solid.high = {std::max(solid.high.x, p.x), std::max(solid.high.y, p.y), std::max(solid.high.z, p.z)};
            }
            for (const auto& t : mesh.triangles) all.triangles.push_back({first + t[0], first + t[1], first + t[2]});
            built.push_back(std::move(solid));
        }
        if (all.triangles.empty()) return {};
        UTA_TRY(auto shape, meshShape(all, false, [](const Vec3& p) { return p; }, "the recipe's builds"));
        builtShape = shape;
        builtBounds = boundsOf(shape, JPH::Mat44::sIdentity());
        return {};
    }

    /// Whether `p` is in solid, in the level, a built solid or a mover. A body whose centre
    /// is deep in solid touches no surface, so the mesh alone cannot see it.
    /// A mover with no surface is skipped: its tree may read solid
    /// everywhere, and it blocks nothing.
    [[nodiscard]] bool inSolid(const Vec3& p) const {
        if (!isEmpty(levelTree, p)) return true;
        if (std::ranges::any_of(built, [&](const BuiltSolid& b) { return b.near(p, p) && !isEmpty(b.tree, p); }))
            return true;
        return std::ranges::any_of(movers, [&](const Mover& m) {
            if (m.shape == nullptr) return false;
            const auto q = intoPivot(m, p);
            return q && !isEmpty(m.tree, *q);
        });
    }

    /// The deepest overlap of a body at `at` with any surface. Asked before a
    /// sweep, because the cast ignores a face it moves away from, so a body
    /// half through a wall would otherwise pass for free. A face is only met
    /// from its front: a body whose centre is behind one is in solid, which
    /// inSolid answers first.
    [[nodiscard]] OverlapCollector overlap(const JPH::Shape& body, const Vec3& at) const {
        const JPH::CollideShapeSettings settings;
        OverlapCollector deepest;
        eachTarget(reachOf(body, at, {}), [&](const JPH::Shape& target, JPH::Mat44Arg place) {
            JPH::CollisionDispatch::sCollideShapeVsShape(&body, &target, JPH::Vec3::sOne(), JPH::Vec3::sOne(),
                                                         placeAt(at), place, JPH::SubShapeIDCreator(),
                                                         JPH::SubShapeIDCreator(), settings, deepest);
        });
        return deepest;
    }

    /// Each shape a body within `reach` may collide with, with its
    /// placement: the level, and the built solids, each mover and each
    /// blocking actor whose box meets `reach` (UTA-0589).
    template <typename Visit>
    void eachTarget(const JPH::AABox& reach, Visit visit) const {
        if (level != nullptr) visit(*level, JPH::Mat44::sIdentity());
        if (builtShape != nullptr && builtBounds.Overlaps(reach)) visit(*builtShape, JPH::Mat44::sIdentity());
        for (const Mover& m : movers)
            if (m.shape != nullptr && m.bounds.Overlaps(reach)) visit(*m.shape, m.place);
        for (const PlacedBlocker& b : blockers)
            if (b.bounds.Overlaps(reach)) visit(*b.shape, b.place);
    }
};

BodyWorld::BodyWorld(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {}
BodyWorld::BodyWorld(BodyWorld&&) noexcept = default;
BodyWorld& BodyWorld::operator=(BodyWorld&&) noexcept = default;
BodyWorld::~BodyWorld() = default;

Result<BodyWorld> BodyWorld::build(const ubundle::Collision& collision,
                                   std::span<const ubundle::MoverShape> movers,
                                   std::span<const Blocker> blockers) {
    if (!startJolt()) return fail(ErrorCode::InvalidArgument, "Jolt was built with other settings than this program");
    auto state = std::make_unique<State>();

    state->levelTree = collision.level;
    const CollisionMesh level = collisionMesh(collision.level);
    if (!level.triangles.empty()) {
        UTA_TRY(auto shape, meshShape(level, false, [](const Vec3& p) { return p; }, "the level"));
        state->level = shape;
    }

    UTA_CHECK(state->addBuilds(collision.builds));

    for (const ubundle::MoverCollision& tree : collision.movers) {
        const auto shape = std::ranges::find(movers, tree.exportIndex, &ubundle::MoverShape::exportIndex);
        if (shape == movers.end())
            return fail(ErrorCode::MalformedData,
                        "mover " + std::to_string(tree.exportIndex) + " has collision but no MOVR shape");
        Mover mover;
        mover.tree = tree.tree;
        mover.mesh = collisionMesh(tree.tree);
        mover.postScale = shape->postScale;
        mover.rotation = shape->rotation;
        mover.turn = rotationOf(shape->rotation);
        mover.location = {shape->location[0], shape->location[1], shape->location[2]};
        mover.exportIndex = tree.exportIndex;
        UTA_TRY(auto made, moverShape(mover, mover.rotation));
        mover.shape = made;
        mover.place = placeAt(mover.location);
        mover.bounds = boundsOf(mover.shape, mover.place);
        state->movers.push_back(std::move(mover));
    }

    // Upright, as a body is; Jolt's cylinder stands along its Y, which is
    // UT99's Z (toJoltDirection). Jolt refuses a rim deeper than half the
    // cylinder, so a small one's is cut to fit.
    for (const Blocker& blocker : blockers) {
        const double rim = std::min({RIM, blocker.radius / 2, blocker.halfHeight / 2});
        const JPH::CylinderShapeSettings settings(static_cast<float>(blocker.halfHeight * TO_JOLT),
                                                  static_cast<float>(blocker.radius * TO_JOLT),
                                                  static_cast<float>(rim * TO_JOLT));
        const JPH::ShapeSettings::ShapeResult made = settings.Create();
        if (made.HasError())
            return fail(ErrorCode::MalformedData, "a blocking actor's cylinder was refused: " +
                                                      std::string(made.GetError()));
        PlacedBlocker placed{JPH::RefConst<JPH::Shape>(made.Get()), placeAt(blocker.location)};
        placed.bounds = boundsOf(placed.shape, placed.place);
        state->blockers.push_back(std::move(placed));
    }
    return BodyWorld(std::move(state));
}

std::size_t BodyWorld::moverCount() const noexcept { return state_->movers.size(); }

Result<void> BodyWorld::placeMover(std::size_t i, const Vec3& location,
                                   const std::array<std::int32_t, 3>& rotation) {
    if (i >= state_->movers.size())
        return fail(ErrorCode::InvalidArgument, "no mover " + std::to_string(i) + "; the world holds " +
                                                    std::to_string(state_->movers.size()));
    Mover& mover = state_->movers[i];
    // A turn rebuilds the mesh: a postScale after the rotation is not a
    // rotation and a scale Jolt can place a shape by. A move only re-places it.
    if (rotation != mover.rotation) {
        UTA_TRY(auto made, moverShape(mover, rotation));
        mover.shape = made;
        mover.rotation = rotation;
        mover.turn = rotationOf(rotation);
    }
    mover.location = location;
    mover.place = placeAt(location);
    mover.bounds = boundsOf(mover.shape, mover.place);
    return {};
}

BodyHit BodyWorld::sweep(const BodySize& size, const Vec3& from, const Vec3& to) const {
    const Vec3 delta = to - from;
    const double moveLength = length(delta);
    JPH::CylinderShape body(static_cast<float>(size.halfHeight * TO_JOLT), static_cast<float>(size.radius * TO_JOLT),
                            static_cast<float>(RIM * TO_JOLT));
    body.SetEmbedded();

    // A body overlapping something does not move (SS 4.4). With its centre
    // in empty space, the way out is the deepest overlap's. With its centre
    // in solid there is no telling: a face knows its plane, not which side
    // of it is solid, so its push may lead deeper in.
    if (state_->inSolid(from)) return BodyHit{0, {}, true};
    const OverlapCollector stuck = state_->overlap(body, from);
    if (stuck.depth > 0) return BodyHit{0, unit(fromJoltDirection(-stuck.axis)), true};

    const JPH::ShapeCast cast(&body, JPH::Vec3::sOne(), placeAt(from), toJoltDirection(delta));
    JPH::ShapeCastSettings settings;
    settings.mActiveEdgeMovementDirection = toJoltDirection(delta);
    // Two hits closer than OVERLAP apart are one moment.
    const auto slackOf = [](double reached) { return reached > 0 ? static_cast<float>(OVERLAP / reached) : 0.0F; };
    NearestCollector closest(slackOf(moveLength));
    const JPH::AABox reach = reachOf(body, from, delta);
    state_->eachTarget(reach, [&](const JPH::Shape& target, JPH::Mat44Arg place) {
        closest.enter(target, place);
        JPH::CollisionDispatch::sCastShapeVsShapeWorldSpace(cast, settings, &target, JPH::Vec3::sOne(), {}, place,
                                                           JPH::SubShapeIDCreator(), JPH::SubShapeIDCreator(),
                                                           closest);
    });
    if (!closest.had()) return BodyHit{};

    const JPH::ShapeCastResult* hit = &closest.hit();
    double contact = closest.fraction() * moveLength;
    // UTA-0526: touching at the start, Jolt's normal comes from the overlap
    // of two shapes a hair apart and may face any way: a floor 0.002 below
    // came back as a wall, and stopped every move down at once. Cast again
    // from SKIN back along the move, where the contact is a real one.
    // UTA-0646: so is a glancing hit whose back-off leaves no travel. Gliding
    // past a pillar's edge 0.002 off it, Jolt met the body 0.1 along a move
    // that, cast from SKIN back, meets nothing. UTA-0683: only a glance; a
    // body standing on a floor meets it head on each tick, and casting again
    // there moved the hit by under 1e-5 and cost a third of a tick.
    const auto facingOf = [&](const JPH::ShapeCastResult& h) {
        return std::abs(dot(unit(delta), unit(fromJoltDirection(-h.mPenetrationAxis))));
    };
    const auto backOff = [&](const JPH::ShapeCastResult& h) { return SKIN / std::max(facingOf(h), GRAZE); };
    NearestCollector again(slackOf(moveLength + SKIN));
    if (moveLength > 0 && (closest.fraction() <= 0 || (contact <= backOff(*hit) && facingOf(*hit) < GLANCE))) {
        const Vec3 back = from - delta * (SKIN / moveLength);
        if (!state_->inSolid(back) && state_->overlap(body, back).depth <= 0) {
            const JPH::ShapeCast recast(&body, JPH::Vec3::sOne(), placeAt(back),
                                        toJoltDirection(delta * ((moveLength + SKIN) / moveLength)));
            // It ends where the first cast does, and starts SKIN back, inside
            // REACH_MARGIN: the first cast's reach holds it.
            state_->eachTarget(reach, [&](const JPH::Shape& target, JPH::Mat44Arg place) {
                again.enter(target, place);
                JPH::CollisionDispatch::sCastShapeVsShapeWorldSpace(recast, settings, &target, JPH::Vec3::sOne(), {},
                                                                   place, JPH::SubShapeIDCreator(),
                                                                   JPH::SubShapeIDCreator(), again);
            });
            // UTA-0550: meeting nothing from before the start to the end,
            // nothing is in the way; the touch only made Jolt stop at once.
            if (!again.had()) return BodyHit{};
            // Met before `from`, it is behind the body, not the surface it touches.
            if (again.fraction() * (moveLength + SKIN) >= SKIN) {
                hit = &again.hit();
                contact = again.fraction() * (moveLength + SKIN) - SKIN;
            }
        }
    }
    // The penetration axis moves the surface out of the body, so the way out
    // for the body, and the surface's normal facing it, is its reverse.
    const Vec3 normal = unit(fromJoltDirection(-hit->mPenetrationAxis));

    const double facing = std::abs(dot(unit(delta), normal));
    const double travel = std::max(0.0, contact - backOff(*hit));
    return BodyHit{moveLength > 0 ? travel / moveLength : 0, normal, false, contact * facing};
}

BodyMove BodyWorld::slide(const BodySize& size, const Vec3& from, const Vec3& delta) const {
    BodyMove move{from, {}};
    Vec3 remaining = delta;
    Vec3 firstNormal{};
    for (int turn = 0, again = 0;; ++turn) {
        const BodyHit hit = sweep(size, move.end, move.end + remaining);
        move.hits.push_back(hit);
        move.end = move.end + remaining * hit.fraction;
        if (hit.fraction >= 1 || hit.startsInside || turn == MAX_SLIDES) break;
        // UTA-0479: a body that has crept to within a hair of a surface is
        // stopped by it at once, along it as much as into it: Jolt reports
        // a touching surface as a hit at the start of any cast. Step back
        // to where a body rests, so the rest of the move can pass along it.
        // The step is taken where the body fits there, not swept: a sweep
        // from here is stopped too. An edge's normal changes with the
        // approach, which is how a body gets closer than SKIN at all.
        if (hit.fraction <= 0 && hit.gap < SKIN / 2) {
            const Vec3 resting = move.end + hit.normal * (SKIN - hit.gap);
            if (fits(size, resting)) move.end = resting;
        }

        const Vec3 rest = remaining * (1 - hit.fraction);
        const Vec3 crease = cross(firstNormal, hit.normal);
        // UTA-0684: crossing a seam between two faces of one flat floor, Jolt
        // can report that floor again though the move runs along it. That is
        // no turn; counted as one, it used up the turns and lost the rest.
        if (turn > 0 && length(crease) < 1e-6 && again < MAX_SEAMS) {
            ++again;
            --turn;
        }
        if (turn == 0 || length(crease) < 1e-6) {
            // Along the surface: the rest of the move less its part into it.
            remaining = rest - hit.normal * dot(rest, hit.normal);
            if (turn == 0) firstNormal = hit.normal;
        } else {
            // Along the crease two surfaces make: the only way left that
            // goes into neither.
            const Vec3 along = unit(crease);
            remaining = along * dot(rest, along);
        }
        if (length(remaining) < SKIN / 8) break;
    }
    return move;
}

BodyHit BodyWorld::trace(const Vec3& from, const Vec3& to) const {
    if (state_->inSolid(from)) return BodyHit{0, {}, true};
    Hit first = uworld::trace(state_->levelTree, from, to);
    const Vec3 low{std::min(from.x, to.x), std::min(from.y, to.y), std::min(from.z, to.z)};
    const Vec3 high{std::max(from.x, to.x), std::max(from.y, to.y), std::max(from.z, to.z)};
    for (const BuiltSolid& solid : state_->built) {
        if (!solid.near(low, high)) continue;
        const Hit hit = uworld::trace(solid.tree, from, to);
        if (hit.fraction < first.fraction) first = hit;
    }
    for (const Mover& mover : state_->movers) {
        if (mover.shape == nullptr) continue;
        const auto a = intoPivot(mover, from);
        const auto b = intoPivot(mover, to);
        if (!a || !b) continue;
        // The pivot map is affine, so a fraction along the mapped segment is
        // the same fraction along this one.
        const Hit hit = uworld::trace(mover.tree, *a, *b);
        if (hit.fraction >= first.fraction) continue;
        // A normal maps back by the transpose of the map's inverse: the turn
        // undone, then divided by the scale.
        const std::array<double, 3> n{hit.normal.x, hit.normal.y, hit.normal.z};
        std::array<double, 3> back{};
        for (int row = 0; row < 3; ++row) {
            for (int col = 0; col < 3; ++col) back[row] += mover.turn[row][col] * n[col];
            back[row] /= mover.postScale[row];
        }
        first = Hit{hit.fraction, Vec3{back[0], back[1], back[2]}};
    }
    if (first.fraction >= 1) return BodyHit{};
    Vec3 normal = unit(first.normal);
    if (dot(normal, to - from) > 0) normal = normal * -1;
    return BodyHit{first.fraction, normal, false};
}

bool BodyWorld::fits(const BodySize& size, const Vec3& at) const {
    JPH::CylinderShape body(static_cast<float>(size.halfHeight * TO_JOLT), static_cast<float>(size.radius * TO_JOLT),
                            static_cast<float>(RIM * TO_JOLT));
    body.SetEmbedded();
    return state_->overlap(body, at).depth == 0 && !state_->inSolid(at);
}

} // namespace uta::uworld
