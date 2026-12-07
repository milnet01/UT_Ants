// The start, the exits, the network's part, and the routes between --
// docs/specs/UTA-0121-bot-path-seeds.md SS 4.3, SS 4.6 and SS 4.7; INV-5 to
// INV-8 and INV-10 to INV-14.

#include "Seeds.h"

#include "Walkable.h"
#include "common/Json.h"
#include "ubake/Actors.h"
#include "ubake/Bake.h"
#include "ubake/Collision.h"
#include "ubake/Movers.h"
#include "unav/Build.h"
#include "unav/Reach.h"
#include "upkg/Geometry.h"
#include "upkg/Level.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <queue>
#include <set>
#include <sstream>

namespace uta::paths {
namespace {

using ubundle::ActorClass;
using ubundle::ActorPlacement;
using ubundle::PropertyRecord;
using ubundle::isOrDescendsFrom;
using ubundle::ValueKind;

/// SS 3 decision 8: a hop's longest, and how near another navigation point a
/// node may stand.
constexpr double LONGEST_HOP = 350;
constexpr double TOO_NEAR = 50;

/// SS 3 decision 10: a walking bot at SS 3 decision 4's body. unav's default
/// PawnMoves is that bot -- every EReachSpecFlags value but R_FLY, measured at
/// 125 -- so ut-paths and unav cannot disagree about it again (UTA-0219).
constexpr unav::PawnMoves BOT{};
static_assert(BOT.collisionRadius == RADIUS && BOT.collisionHeight == HALF_HEIGHT);

/// SS 4.6's touching test: inside the exit's collision cylinder grown by the
/// body. SS 4.7 applies it to a navigation point by the same test a spot uses,
/// so both callers share this one.
bool touches(const Vec3& p, const Cylinder& exit) {
    return horizontal(p, exit.centre) <= exit.radius + RADIUS
           && std::abs(p.z - exit.centre.z) <= exit.height + HALF_HEIGHT;
}

/// FReachSpec::supports for that bot at SS 3 decision 4's body.
bool walkable(const unav::NavEdge& edge) {
    return unav::mayTraverse(edge, BOT);
}

constexpr std::array<double, 3> HEIGHTS = {-HALF_HEIGHT + STEP + 1, 0, HALF_HEIGHT - 1};

// ------------------------------------------------------------------ SS 4.6

template <class T>
Result<T> naming(Result<T> result, std::string_view mapName) {
    if (!result.has_value())
        return std::unexpected(result.error().withContext("reading " + std::string(mapName)));
    return result;
}

/// The actor's own record, else its class default (UTA-0110 SS 4.6's order).
const PropertyRecord* resolved(std::string_view name, ValueKind kind, const ActorPlacement& actor,
                               const ActorClass& actorClass) {
    return ubake::detail::resolvedRecord(
        name, actor.properties, actorClass.defaults,
        [kind](const PropertyRecord& record) { return record.kind == kind; });
}

/// The event names an actor fires, case-folded: its resolved Event, BumpEvent,
/// PlayerBumpEvent and FirstHatePlayerEvent, and every OutEvents element, the
/// actor's own element over its class default's (SS 3 decision 10).
///
/// unav's `buildWiringGraph` (src/unav/Build.cpp) answers the same question
/// differently, under UTA-0006: it matches case-exactly, reads `Event` alone,
/// and reads only the actor's own properties. A change to either is not a
/// change to the other; swapping this for `unav::firedBy` would change which
/// teleporters count as dead ends below.
std::set<std::string> eventsOf(const ActorPlacement& actor, const ActorClass& actorClass) {
    std::set<std::string> fired;
    for (const std::string_view field : {"event", "bumpevent", "playerbumpevent", "firsthateplayerevent"})
        if (const PropertyRecord* record = resolved(field, ValueKind::Name, actor, actorClass))
            fired.insert(ubake::detail::fold(std::get<std::string>(record->value)));
    std::map<std::uint32_t, std::string> outEvents;
    for (const auto* list : {&actorClass.defaults, &actor.properties})
        for (const PropertyRecord& record : *list)
            if (record.kind == ValueKind::Name && ubake::detail::fold(record.name) == "outevents")
                outEvents[record.arrayIndex] = std::get<std::string>(record.value);
    for (const auto& [index, name] : outEvents) fired.insert(ubake::detail::fold(name));
    fired.erase("");
    fired.erase("none");
    return fired;
}

/// A Location neither the actor nor its class sets is Actor.uc's, the origin.
Vec3 locationOf(const ActorPlacement& actor, const ActorClass& actorClass) {
    const PropertyRecord* record = resolved("location", ValueKind::Vector, actor, actorClass);
    if (record == nullptr) return {};
    const auto& value = std::get<std::array<float, 3>>(record->value);
    return {value[0], value[1], value[2]};
}

/// A float neither the actor nor its class sets reads 0. On an install the
/// class's merged defaults always carry Actor.uc's collision size.
double floatOf(std::string_view name, const ActorPlacement& actor, const ActorClass& actorClass) {
    const PropertyRecord* record = resolved(name, ValueKind::Float, actor, actorClass);
    return record == nullptr ? 0 : std::get<float>(record->value);
}

const ActorPlacement* placementOf(const ubundle::Placements& placements, std::uint32_t exportIndex) {
    const auto found = std::lower_bound(
        placements.actors.begin(), placements.actors.end(), exportIndex,
        [](const ActorPlacement& actor, std::uint32_t index) { return actor.exportIndex < index; });
    return found != placements.actors.end() && found->exportIndex == exportIndex ? &*found : nullptr;
}

/// A mover's rotation as the exact sine and cosine of 2 pi angle / 65536 --
/// UTA-0149: worked out once per mover rather than once per point.
struct Turn {
    double cosRoll, sinRoll, cosPitch, sinPitch, cosYaw, sinYaw;
};

Turn turnOf(const ubundle::MoverShape& shape) {
    const auto radians = [](std::int32_t units) { return 2 * std::numbers::pi * units / 65536.0; };
    const double pitch = radians(shape.rotation[0]);
    const double yaw = radians(shape.rotation[1]);
    const double roll = radians(shape.rotation[2]);
    return {std::cos(roll), std::sin(roll), std::cos(pitch), std::sin(pitch), std::cos(yaw), std::sin(yaw)};
}

/// UTA-0119 SS 4.5: a pivot-space point placed at location + postScale (Y P
/// R q). The arithmetic is in the order it always was, so each point is the
/// same double it was when the sines were taken per point.
Vec3 placed(const ubundle::MoverShape& shape, const Turn& t, const std::array<float, 3>& q) {
    Vec3 v{q[0], t.cosRoll * q[1] + t.sinRoll * q[2], -t.sinRoll * q[1] + t.cosRoll * q[2]};
    v = {t.cosPitch * v.x - t.sinPitch * v.z, v.y, t.sinPitch * v.x + t.cosPitch * v.z};
    v = {t.cosYaw * v.x - t.sinYaw * v.y, t.sinYaw * v.x + t.cosYaw * v.y, v.z};
    return {shape.location[0] + shape.postScale[0] * v.x, shape.location[1] + shape.postScale[1] * v.y,
            shape.location[2] + shape.postScale[2] * v.z};
}

// ------------------------------------------------------------------ SS 4.7

/// Whether the segment from `a` to `b` meets `box`, by slabs.
bool meets(const Vec3& a, const Vec3& b, const Box& box) {
    const std::array<double, 3> start{a.x, a.y, a.z};
    const std::array<double, 3> step{b.x - a.x, b.y - a.y, b.z - a.z};
    const std::array<double, 3> low{box.min.x, box.min.y, box.min.z};
    const std::array<double, 3> high{box.max.x, box.max.y, box.max.z};
    double enter = 0;
    double leave = 1;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        if (step[axis] == 0) {
            if (start[axis] < low[axis] || start[axis] > high[axis]) return false;
            continue;
        }
        double t0 = (low[axis] - start[axis]) / step[axis];
        double t1 = (high[axis] - start[axis]) / step[axis];
        if (t0 > t1) std::swap(t0, t1);
        enter = std::max(enter, t0);
        leave = std::min(leave, t1);
        if (enter > leave) return false;
    }
    return true;
}

/// `box` grown by the body: R across, H up and down.
Box grown(const Box& box) {
    const Vec3 body{RADIUS, RADIUS, HALF_HEIGHT};
    return {box.min - body, box.max + body};
}

/// What a hop is checked against.
struct Hops {
    const Scene& scene;
    const WalkGraph& graph;
    const std::vector<bool>& moverSpot;

    /// A spot that is not a mover spot within a column's spacing of `p`
    /// horizontally and within a step of its height.
    bool floorUnder(const Vec3& p) const {
        const auto column = static_cast<std::int32_t>(std::lround((p.x - graph.origin.x) / COLUMN));
        const auto row = static_cast<std::int32_t>(std::lround((p.y - graph.origin.y) / COLUMN));
        for (std::int32_t c = column - 1; c <= column + 1; ++c)
            for (std::int32_t r = row - 1; r <= row + 1; ++r) {
                const WalkGraph::Range cell = graph.cell(c, r);
                for (std::uint32_t s = cell.begin; s < cell.end; ++s) {
                    const Vec3& centre = graph.spots[s].centre;
                    if (!moverSpot[s] && horizontal(centre, p) <= COLUMN
                        && std::abs(centre.z - p.z) <= STEP)
                        return true;
                }
            }
        return false;
    }

    /// SS 4.7's allowed hop.
    bool allowed(const Vec3& from, const Vec3& to) const {
        const Vec3 delta = to - from;
        const double span = length(delta);
        if (span > LONGEST_HOP) return false;
        // The centre segment and one `R` to each side, so a body does not clip
        // a corner the centre misses (UTA-0196).
        const double across = std::hypot(delta.x, delta.y);
        const Vec3 side = across > 0 ? Vec3{-delta.y / across * RADIUS, delta.x / across * RADIUS, 0} : Vec3{};
        for (const double height : HEIGHTS)
            for (const double sign : {-1.0, 0.0, 1.0}) {
                const Vec3 shift = Vec3{0, 0, height} + side * sign;
                if (trace(scene.tree, from + shift, to + shift).fraction < 1) return false;
            }
        for (const Box& mover : scene.movers)
            if (meets(from, to, grown(mover))) return false;
        for (double along = 0; along < span; along += COLUMN)
            if (!floorUnder(from + delta * (along / span))) return false;
        return floorUnder(to) && !nearSlope(from, to);
    }

    /// UTA-0267: a floor too steep to stand on within `R` + 2 horizontally of
    /// the centre segment, between the hop's head and a step under its floor,
    /// read every 2. UT's builder refuses most hops passing within `R` + 1 of
    /// one, and links those keeping further off; the extra 1 covers what a
    /// read every 2 misses.
    bool nearSlope(const Vec3& from, const Vec3& to) const {
        constexpr double REACH = RADIUS + 2;
        constexpr double SAMPLE = 2;
        const double dx = to.x - from.x;
        const double dy = to.y - from.y;
        const double across2 = dx * dx + dy * dy;
        for (double x = std::min(from.x, to.x) - REACH; x <= std::max(from.x, to.x) + REACH; x += SAMPLE)
            for (double y = std::min(from.y, to.y) - REACH; y <= std::max(from.y, to.y) + REACH; y += SAMPLE) {
                const double t = across2 > 0
                                     ? std::clamp(((x - from.x) * dx + (y - from.y) * dy) / across2, 0.0, 1.0)
                                     : 0.0;
                if (std::hypot(x - from.x - t * dx, y - from.y - t * dy) > REACH) continue;
                const double z = from.z + (to.z - from.z) * t;
                const Hit hit = trace(scene.tree, {x, y, z + HALF_HEIGHT - 1}, {x, y, z - HALF_HEIGHT - STEP});
                // A start inside solid is a wall, which the traces above own.
                if (hit.fraction > 0 && hit.fraction < 1 && hit.normal.z < FLOOR_Z) return true;
            }
        return false;
    }
};

/// The shortest path, by distance, from any of `sources` to a spot `goal`
/// marks, over spots `removed` does not mark; empty when there is none.
std::vector<std::uint32_t> shortestPath(const WalkGraph& graph, const std::vector<std::uint32_t>& sources,
                                        const std::vector<bool>& goal, const std::vector<bool>& removed) {
    constexpr double NONE = std::numeric_limits<double>::infinity();
    std::vector<double> distance(graph.spots.size(), NONE);
    std::vector<std::uint32_t> previous(graph.spots.size(), std::numeric_limits<std::uint32_t>::max());
    using Entry = std::pair<double, std::uint32_t>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> queue;
    for (const std::uint32_t source : sources) {
        if (removed[source] || distance[source] == 0) continue;
        distance[source] = 0;
        queue.emplace(0, source);
    }
    while (!queue.empty()) {
        const auto [reached, at] = queue.top();
        queue.pop();
        if (reached > distance[at]) continue;
        if (goal[at]) {
            std::vector<std::uint32_t> path;
            for (std::uint32_t step = at; step != std::numeric_limits<std::uint32_t>::max();
                 step = previous[step])
                path.push_back(step);
            std::reverse(path.begin(), path.end());
            return path;
        }
        for (const std::uint32_t next : graph.joins[at]) {
            if (removed[next]) continue;
            const double through = reached + length(graph.spots[next].centre - graph.spots[at].centre);
            if (through < distance[next]) {
                distance[next] = through;
                previous[next] = at;
                queue.emplace(through, next);
            }
        }
    }
    return {};
}

/// SS 4.7's nodes along a found path, appended to `nodes`.
void chain(const Hops& hops, const std::vector<std::uint32_t>& path, std::vector<Vec3>& nodes) {
    const auto spot = [&](std::size_t k) { return hops.graph.spots[path[k]].centre; };
    // The navigation point or node already proposed nearest `p`, within TOO_NEAR.
    const auto nearPoint = [&](const Vec3& p) -> std::optional<Vec3> {
        std::optional<Vec3> nearest;
        double best = TOO_NEAR;
        const std::array<const std::vector<Vec3>*, 2> lists = {&hops.scene.network, &nodes};
        for (const std::vector<Vec3>* points : lists)
            for (const Vec3& point : *points)
                if (const double distance = length(point - p); distance <= best) {
                    best = distance;
                    nearest = point;
                }
        return nearest;
    };

    Vec3 last = spot(0);
    for (std::size_t at = 0; at + 1 < path.size();) {
        // The furthest spot along the path with an allowed hop from the
        // chain's last point; where none has one, the next, so the chain moves.
        std::size_t next = at + 1;
        for (std::size_t k = path.size() - 1; k > at; --k)
            if (hops.allowed(last, spot(k))) {
                next = k;
                break;
            }
        Vec3 taken = spot(next);
        bool proposed = true;
        if (const std::optional<Vec3> point = nearPoint(taken)) {
            if (hops.allowed(last, *point)) {
                taken = *point;
                proposed = false;
            } else {
                // The furthest spot with an allowed hop and no such point
                // within TOO_NEAR; failing that, the spot itself. Below
                // `next` only: the search above found no allowed hop past it,
                // and `next` itself has such a point.
                for (std::size_t k = next; k-- > at + 1;)
                    if (hops.allowed(last, spot(k)) && !nearPoint(spot(k))) {
                        next = k;
                        taken = spot(k);
                        break;
                    }
            }
        }
        if (proposed) nodes.push_back(taken);
        last = taken;
        at = next;
    }
}

/// The network's edges by node, both ways -- UTA-0149: built once, so a reach
/// does not scan every edge for every node it takes off its list.
struct Adjacency {
    std::vector<std::vector<std::size_t>> forward;  ///< heads, by tail
    std::vector<std::vector<std::size_t>> backward; ///< tails, by head
};

Adjacency adjacencyOf(const Scene& scene) {
    Adjacency out;
    out.forward.resize(scene.network.size());
    out.backward.resize(scene.network.size());
    for (const auto& [tail, head] : scene.edges) {
        if (tail >= scene.network.size() || head >= scene.network.size()) continue;
        out.forward[tail].push_back(head);
        out.backward[head].push_back(tail);
    }
    return out;
}

/// Every node the network reaches from `from`, over its edges forward or, with
/// `backward`, against them. A set, so the order it is found in does not matter.
std::vector<bool> reach(const Adjacency& adjacency, std::size_t from, bool backward) {
    const auto& next = backward ? adjacency.backward : adjacency.forward;
    std::vector<bool> reached(next.size(), false);
    std::vector<std::size_t> pending{from};
    reached[from] = true;
    while (!pending.empty()) {
        const std::size_t at = pending.back();
        pending.pop_back();
        for (const std::size_t there : next[at]) {
            if (reached[there]) continue;
            reached[there] = true;
            pending.push_back(there);
        }
    }
    return reached;
}

/// SS 4.7's regions: every spot reachable from a spot `from` marks, over the
/// walk graph's joins, mover spots kept.
std::vector<bool> region(const WalkGraph& graph, std::vector<bool> from) {
    std::vector<std::uint32_t> pending;
    for (std::uint32_t s = 0; s < from.size(); ++s)
        if (from[s]) pending.push_back(s);
    while (!pending.empty()) {
        const std::uint32_t at = pending.back();
        pending.pop_back();
        for (const std::uint32_t next : graph.joins[at])
            if (!from[next]) {
                from[next] = true;
                pending.push_back(next);
            }
    }
    return from;
}

std::optional<std::size_t> nearestNode(const Scene& scene, const Vec3& to) {
    std::optional<std::size_t> nearest;
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < scene.network.size(); ++i)
        if (const double distance = length(scene.network[i] - to); distance < best) {
            best = distance;
            nearest = i;
        }
    return nearest;
}

// ------------------------------------------------------------------ SS 4.3

/// A float's shortest round-trip decimal (SS 4.3's numbers), or null for one
/// that is not finite: JSON has no nan or inf.
std::string number(double value) {
    // The magnitude first: narrowing a double past FLT_MAX is undefined
    // (cpp.md SS Range guards; UTA-0372).
    if (!std::isfinite(value) || std::fabs(value) > std::numeric_limits<float>::max()) return "null";
    std::array<char, 32> text{};
    const auto written = std::to_chars(text.data(), text.data() + text.size(), static_cast<float>(value));
    return std::string(text.data(), written.ptr);
}

std::string_view routeName(Route route) {
    switch (route) {
    case Route::Found: return "found";
    case Route::Mover: return "mover";
    case Route::None: return "none";
    }
    return "none"; // unreachable: every enumerator is named above
}

/// SS 4.3's `noRoute` value, quoted, or `null` for a routed exit.
std::string_view noRouteValue(NoRoute why) {
    switch (why) {
    case NoRoute::Routed: return "null";
    case NoRoute::StartOffGraph: return "\"startOffGraph\"";
    case NoRoute::ExitOffGraph: return "\"exitOffGraph\"";
    case NoRoute::Teleporter: return "\"teleporter\"";
    case NoRoute::Mover: return "\"mover\"";
    case NoRoute::Walled: return "\"walled\"";
    }
    return "null"; // unreachable: every enumerator is named above
}

/// SS 4.6's off-world test, on the resolved Location -- PER AXIS, so a
/// position clamped on one axis alone is caught. 32767 and not 32768: two
/// maps record their exit one unit inside the bound.
bool offWorld(const Vec3& p) {
    constexpr double BOUND = 32767;
    return std::abs(p.x) >= BOUND || std::abs(p.y) >= BOUND || std::abs(p.z) >= BOUND;
}

void writePoint(std::ostream& out, const Vec3& p) {
    out << "{\"x\": " << number(p.x) << ", \"y\": " << number(p.y) << ", \"z\": " << number(p.z);
}

} // namespace

Result<Scene> sceneOf(const upkg::Package& map, std::string_view mapName,
                      const upkg::PackageResolver& resolver, Exits exits) {
    // The level and its tree, the network and the actors, as the bake reads them.
    UTA_TRY(const upkg::ExportEntry* const levelExport, ubake::detail::findLevel(map, mapName));
    UTA_TRY(const upkg::Level level, naming(upkg::readLevel(map, *levelExport), mapName));
    UTA_TRY(const upkg::ExportEntry* const modelExport, ubake::detail::findModel(map, level, mapName));
    UTA_TRY(const upkg::Model model, naming(upkg::readModel(map, *modelExport), mapName));
    Scene scene;
    UTA_TRY(scene.tree, naming(ubake::buildCollision(model), mapName));
    UTA_TRY(const unav::NavGraph nav, naming(unav::buildNavGraph(map, level, resolver), mapName));
    UTA_TRY(const ubake::Actors actors, naming(ubake::buildActors(map, mapName, level, resolver), mapName));
    const ubundle::Placements& placements = actors.placements;

    // The start and the exits, in the level's actor order. A map can name one
    // actor in two slots, and SS 4.6's exits are the actors, each once, so a
    // repeated slot is skipped as buildActors skips it (UTA-0110 SS 4.5 step 1).
    bool started = false;
    std::set<std::int32_t> seenSlots;
    for (const upkg::ObjectReference slot : level.actors) {
        // An import or null slot's index() counts another table. buildActors
        // refuses an import slot first today; this keeps the loop honest alone
        // (UTA-0224).
        if (slot.kind() != upkg::ObjectReferenceKind::Export) continue;
        if (!seenSlots.insert(slot.raw()).second) continue;
        const ActorPlacement* actor = placementOf(placements, slot.index());
        if (actor == nullptr) continue;
        const ActorClass& actorClass = placements.classes[actor->classIndex];
        // Each test takes the class or a subclass, whatever package declares
        // it (SS 4.6).
        if (!started && isOrDescendsFrom(actorClass, "engine.playerstart")) {
            scene.start = locationOf(*actor, actorClass);
            started = true;
        }
        if (isOrDescendsFrom(actorClass, "monsterhunt.monsterend"))
            scene.exits.push_back(Cylinder{locationOf(*actor, actorClass),
                                           floatOf("collisionradius", *actor, actorClass),
                                           floatOf("collisionheight", *actor, actorClass)});
        if (isOrDescendsFrom(actorClass, "engine.teleporter"))
            scene.teleporters.push_back(locationOf(*actor, actorClass));
    }
    if (!started) return fail(ErrorCode::MalformedData, "reading " + std::string(mapName) + ": the map has no PlayerStart");
    if (scene.exits.empty() && exits == Exits::Required)
        return fail(ErrorCode::MalformedData, "reading " + std::string(mapName) + ": the map has no MonsterEnd");

    // The network, each node at its actor's Location. A navigation point that
    // is not one of the level's actors is not in its world, and is dropped
    // with its edges: its position stays `dropped`.
    const std::size_t dropped = nav.nodes.size();
    std::vector<std::size_t> position(nav.nodes.size(), dropped);
    for (std::size_t i = 0; i < nav.nodes.size(); ++i) {
        const ActorPlacement* actor = placementOf(placements, nav.nodes[i].exportIndex);
        if (actor == nullptr) continue;
        position[i] = scene.network.size();
        scene.network.push_back(locationOf(*actor, placements.classes[actor->classIndex]));
    }
    // A teleporter that starts switched off and whose Tag no OTHER actor's
    // event names sends nobody on (SS 3 decision 10). Each tag maps to the
    // actors firing it, so a teleporter naming itself is not counted.
    std::map<std::string, std::set<const ActorPlacement*>> firedBy;
    for (const ActorPlacement& actor : placements.actors)
        for (const std::string& name : eventsOf(actor, placements.classes[actor.classIndex]))
            firedBy[name].insert(&actor);
    std::vector<bool> deadEnd(nav.nodes.size(), false);
    for (std::size_t i = 0; i < nav.nodes.size(); ++i) {
        const ActorPlacement* actor = placementOf(placements, nav.nodes[i].exportIndex);
        if (actor == nullptr) continue;
        const ActorClass& actorClass = placements.classes[actor->classIndex];
        if (!isOrDescendsFrom(actorClass, "engine.teleporter")) continue;
        const PropertyRecord* enabled = resolved("benabled", ValueKind::Bool, *actor, actorClass);
        const PropertyRecord* tag = resolved("tag", ValueKind::Name, *actor, actorClass);
        if (enabled == nullptr || std::get<bool>(enabled->value) || tag == nullptr) continue;
        const std::string folded = ubake::detail::fold(std::get<std::string>(tag->value));
        if (folded.empty() || folded == "none") continue;
        const auto found = firedBy.find(folded);
        deadEnd[i] = found == firedBy.end()
                     || std::ranges::all_of(found->second, [&](const ActorPlacement* by) { return by == actor; });
    }

    // Only the edges a walking bot may use (SS 3 decision 10), and never a
    // pruned one: UT's route search does not follow them (UTA-0266). A
    // teleporter's link to its destination is its R_SPECIAL edge, which a
    // dead-end teleporter loses (INV-16).
    for (const unav::NavEdge& edge : nav.edges)
        if (walkable(edge) && edge.pruned == 0 && position[edge.from] != dropped
            && position[edge.to] != dropped && !((edge.reachFlags & unav::R_SPECIAL) != 0 && deadEnd[edge.from]))
            scene.edges.emplace_back(position[edge.from], position[edge.to]);

    // Each mover's box: its tree placed by its MOVR shape (UTA-0111 SS 4.5).
    // The shape's materials are not wanted, so none is looked up.
    const ubake::MaterialLookup noMaterial = [](upkg::ObjectReference, bool) -> const ubake::SurfaceMaterial* {
        return nullptr;
    };
    UTA_TRY(const std::vector<ubake::MoverSite> movers, naming(ubake::findMovers(map, placements), mapName));
    for (const ubake::MoverSite& mover : movers) {
        auto moverModel = upkg::readModel(map, *mover.model);
        if (!moverModel.has_value())
            return std::unexpected(moverModel.error()
                                       .withContext("reading mover " + placements.actors[mover.placement].path)
                                       .withContext("reading " + std::string(mapName)));
        UTA_TRY(const ubundle::MoverShape shape,
                naming(ubake::buildMover(mover, *moverModel, placements, noMaterial), mapName));
        UTA_TRY(const ubundle::MoverCollision tree,
                naming(ubake::buildMoverCollision(mover, *moverModel, placements), mapName));
        if (tree.tree.points.empty()) continue;
        const Turn turn = turnOf(shape);
        Box box{placed(shape, turn, tree.tree.points[0]), placed(shape, turn, tree.tree.points[0])};
        for (const auto& point : tree.tree.points) {
            const Vec3 p = placed(shape, turn, point);
            box.min = {std::min(box.min.x, p.x), std::min(box.min.y, p.y), std::min(box.min.z, p.z)};
            box.max = {std::max(box.max.x, p.x), std::max(box.max.y, p.y), std::max(box.max.z, p.z)};
        }
        scene.movers.push_back(box);
    }
    return scene;
}

Proposal propose(const Scene& scene, bool partitioned) {
    return propose(scene, walkGraph(scene.tree), partitioned);
}

Proposal propose(const Scene& scene, const WalkGraph& graph, bool partitioned) {
    Proposal proposal;

    // A spot whose body box overlaps a mover's box is a mover spot.
    std::vector<bool> moverSpot(graph.spots.size(), false);
    const Vec3 body{RADIUS, RADIUS, HALF_HEIGHT};
    for (std::size_t s = 0; s < graph.spots.size(); ++s) {
        const Vec3 low = graph.spots[s].centre - body;
        const Vec3 high = graph.spots[s].centre + body;
        for (const Box& mover : scene.movers)
            if (low.x <= mover.max.x && high.x >= mover.min.x && low.y <= mover.max.y
                && high.y >= mover.min.y && low.z <= mover.max.z && high.z >= mover.min.z)
                moverSpot[s] = true;
    }
    const std::vector<bool> keepAll(graph.spots.size(), false);

    // The start part, what the network reaches from the node nearest the
    // start, and the spots its nodes and the start are placed at.
    std::vector<std::optional<std::uint32_t>> placedNode;
    for (const Vec3& node : scene.network) placedNode.push_back(place(graph, node));
    const std::optional<std::size_t> startNode = nearestNode(scene, scene.start);
    const Adjacency adjacency = adjacencyOf(scene);
    const std::vector<bool> startPart =
        startNode ? reach(adjacency, *startNode, false) : std::vector<bool>(scene.network.size(), false);
    std::vector<std::uint32_t> sources;
    for (std::size_t i = 0; i < scene.network.size(); ++i)
        if (startPart[i] && placedNode[i]) sources.push_back(*placedNode[i]);
    if (const auto startSpot = place(graph, scene.start)) sources.push_back(*startSpot);

    // SS 4.7's Why no route: the start's region, and each teleporter's spot.
    std::vector<bool> fromSources(graph.spots.size(), false);
    for (const std::uint32_t source : sources) fromSources[source] = true;
    const std::vector<bool> startRegion = region(graph, fromSources);
    std::vector<bool> teleporterSpot(graph.spots.size(), false);
    for (const Vec3& teleporter : scene.teleporters)
        if (const auto spot = place(graph, teleporter)) teleporterSpot[*spot] = true;
    const auto why = [&](const std::vector<bool>& goal) {
        if (sources.empty()) return NoRoute::StartOffGraph;
        if (std::find(goal.begin(), goal.end(), true) == goal.end()) return NoRoute::ExitOffGraph;
        const std::vector<bool> exitRegion = region(graph, goal);
        bool teleporter = false;
        bool mover = false;
        for (std::size_t s = 0; s < graph.spots.size(); ++s)
            if (startRegion[s] || exitRegion[s]) {
                teleporter = teleporter || teleporterSpot[s];
                mover = mover || moverSpot[s];
            }
        return teleporter ? NoRoute::Teleporter : mover ? NoRoute::Mover : NoRoute::Walled;
    };

    const Hops hops{scene, graph, moverSpot};
    // UTA-0267: a found path passing near a slope is searched again without
    // the mover spots and every spot a slope lies near; where that search
    // finds nothing, the first path stands. That set of spots is worked out
    // the first time a path passes a slope.
    std::optional<std::vector<bool>> moverOrSlope;
    const auto spotNearSlope = [&](std::uint32_t s) {
        return hops.nearSlope(graph.spots[s].centre, graph.spots[s].centre);
    };
    const auto aroundSlopes = [&](std::vector<std::uint32_t> path, const std::vector<std::uint32_t>& from,
                                  const std::vector<bool>& goal) {
        if (std::none_of(path.begin(), path.end(), spotNearSlope)) return path;
        if (!moverOrSlope) {
            moverOrSlope = moverSpot;
            for (std::uint32_t s = 0; s < graph.spots.size(); ++s)
                if (!(*moverOrSlope)[s] && spotNearSlope(s)) (*moverOrSlope)[s] = true;
        }
        // The path's own ends stay usable, so a source or goal beside a slope
        // does not send the route back to the slope's edge.
        std::vector<bool> removed = *moverOrSlope;
        for (std::uint32_t s = 0; s < graph.spots.size(); ++s)
            if (goal[s] && !moverSpot[s]) removed[s] = false;
        for (const std::uint32_t s : from)
            if (!moverSpot[s]) removed[s] = false;
        std::vector<std::uint32_t> around = shortestPath(graph, from, goal, removed);
        return around.empty() ? path : around;
    };
    for (const Cylinder& exit : scene.exits) {
        std::vector<bool> goal(graph.spots.size(), false);
        for (std::size_t s = 0; s < graph.spots.size(); ++s)
            goal[s] = touches(graph.spots[s].centre, exit);
        // On a PARTITIONED map, also the spot of any node outside the start
        // part from which the network reaches a node that TOUCHES the exit.
        // Keyed on touching and never on nearest: those are different tests --
        // a distance against SS 4.6's cylinder -- and can name different nodes.
        // Where none touches, the set is empty and no fallback goal is offered.
        if (partitioned) {
            std::vector<bool> reaches(scene.network.size(), false);
            for (std::size_t i = 0; i < scene.network.size(); ++i) {
                if (!touches(scene.network[i], exit)) continue;
                const std::vector<bool> from = reach(adjacency, i, true);
                for (std::size_t n = 0; n < reaches.size(); ++n)
                    reaches[n] = reaches[n] || from[n];
            }
            for (std::size_t i = 0; i < scene.network.size(); ++i)
                if (reaches[i] && !startPart[i] && placedNode[i]) goal[*placedNode[i]] = true;
        }

        if (const auto path = shortestPath(graph, sources, goal, moverSpot); !path.empty()) {
            proposal.routes.push_back(Route::Found);
            proposal.noRoutes.push_back(NoRoute::Routed);
            chain(hops, aroundSlopes(path, sources, goal), proposal.nodes);
        } else if (!shortestPath(graph, sources, goal, keepAll).empty()) {
            proposal.routes.push_back(Route::Mover);
            proposal.noRoutes.push_back(NoRoute::Routed);
        } else {
            proposal.routes.push_back(Route::None);
            proposal.noRoutes.push_back(why(goal));
        }
    }
    return proposal;
}

/// SS 4.3's per-map file's `schema`.
constexpr int PROPOSAL_SCHEMA = 1;

std::string toJson(std::string_view map, std::string_view md5, std::string_view group,
                   const Scene& scene, const Proposal& proposal) {
    const auto any = [&](Route route) {
        return std::find(proposal.routes.begin(), proposal.routes.end(), route) != proposal.routes.end();
    };
    std::ostringstream out;
    out << "{\n  \"schema\": " << PROPOSAL_SCHEMA << ",\n  \"map\": ";
    tools::writeJsonString(out, map);
    out << ",\n  \"md5\": ";
    tools::writeJsonString(out, md5);
    out << ",\n  \"group\": ";
    tools::writeJsonString(out, group);
    out << ",\n  \"moverOnly\": " << (!any(Route::Found) && any(Route::Mover) ? "true" : "false");

    out << ",\n  \"exits\": [";
    for (std::size_t i = 0; i < scene.exits.size(); ++i) {
        out << (i == 0 ? "\n    " : ",\n    ");
        writePoint(out, scene.exits[i].centre);
        // The mark is INDEPENDENT of the route (SS 4.3): an off-world exit is
        // searched like any other and keeps the word SS 4.7 gave it.
        out << ", \"route\": \""
            << routeName(i < proposal.routes.size() ? proposal.routes[i] : Route::None)
            << "\", \"offWorld\": " << (offWorld(scene.exits[i].centre) ? "true" : "false")
            // A hand-built Proposal may carry no word; it writes null.
            << ", \"noRoute\": "
            << noRouteValue(i < proposal.noRoutes.size() ? proposal.noRoutes[i] : NoRoute::Routed) << "}";
    }
    out << (scene.exits.empty() ? "]" : "\n  ]");

    out << ",\n  \"nodes\": [";
    for (std::size_t i = 0; i < proposal.nodes.size(); ++i) {
        out << (i == 0 ? "\n    " : ",\n    ");
        writePoint(out, proposal.nodes[i]);
        out << '}';
    }
    out << (proposal.nodes.empty() ? "]" : "\n  ]") << "\n}\n";
    return out.str();
}

} // namespace uta::paths
