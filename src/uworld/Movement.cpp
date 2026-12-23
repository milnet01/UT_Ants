// A body's movement by UT99's rules -- Movement.h.
//
// NO PLATFORM MATHS LIBRARY (docs/design.md SS Determinism): the view's axes
// come from core/Angles.h, and lengths from std::sqrt, which IEEE 754 rounds
// correctly.

#include "uworld/Movement.h"

#include "core/Angles.h"

#include <algorithm>


namespace uta::uworld {
namespace {

Vec3 flat(const Vec3& v) { return {v.x, v.y, 0}; }

/// The view's forward and right axes, level with the floor.
struct Axes {
    Vec3 forward, right;
};

Axes axesOf(std::int32_t yaw) {
    const double c = core::cosineOf(yaw), s = core::sineOf(yaw);
    return {{c, s, 0}, {-s, c, 0}};
}

/// The direction the command's keys push, level and of unit length; zero when
/// none are held.
Vec3 pushOf(const MoveCommand& command) {
    const Axes axes = axesOf(command.yaw);
    const Vec3 push = axes.forward * command.forward + axes.right * command.strafe;
    const double l = length(push);
    return l > 0 ? push * (1.0 / l) : Vec3{};
}

/// Walking's new level velocity: braking when no key is held, else turning
/// towards the push at the old speed and accelerating along it, capped.
/// Fitted to run-release, strafe, walk and duck-walk (spec SS 4.3).
Vec3 walkingVelocity(const MoveRules& rules, const Vec3& old, const Vec3& push, bool slow, double dt) {
    const Vec3 v = flat(old);
    if (push == Vec3{}) {
        const Vec3 braked = v - v * (2 * rules.groundFriction * dt);
        if (dot(braked, v) < 0 || dot(braked, braked) < rules.stopSpeed * rules.stopSpeed) return {};
        // A belt can carry a body faster than it runs; its own speed is still
        // capped before the belt pushes again (belt-stand).
        const double speed = length(braked);
        return speed > rules.groundSpeed ? braked * (rules.groundSpeed / speed) : braked;
    }
    const double scale = slow ? rules.walkingPct : 1.0;
    const Vec3 turned = v - (v - push * length(v)) * (rules.groundFriction * dt);
    const Vec3 sped = turned + push * (rules.accelRate * scale * dt);
    const double cap = rules.groundSpeed * scale, l = length(sped);
    return l > cap ? sped * (cap / l) : sped;
}

/// Falling's new level velocity: air control along the push. Below airSpeed
/// it adds freely; at or above, it turns the velocity without speeding it up.
/// Fitted to running-jump, air-strafe and the dodges (spec SS 4.3).
Vec3 airVelocity(const MoveRules& rules, const Vec3& old, const Vec3& push, double dt) {
    const Vec3 v = flat(old);
    const Vec3 sped = v + push * (rules.airControl * rules.accelRate * dt);
    const double before = length(v), after = length(sped);
    if (before >= rules.airSpeed && after > before) return sped * (before / after);
    return sped;
}

/// A dodge's launch velocity: dodgeSpeedXY along the dodge, keeping the
/// velocity across it, and dodgeSpeedZ up.
Vec3 dodgeVelocity(const MoveRules& rules, const Vec3& v, DodgeDir dir, std::int32_t yaw) {
    const Axes axes = axesOf(yaw);
    const bool along = dir == DodgeDir::Forward || dir == DodgeDir::Back;
    const Vec3 axis = along ? axes.forward : axes.right;
    const Vec3 across = along ? axes.right : axes.forward;
    const double sign = dir == DodgeDir::Forward || dir == DodgeDir::Right ? 1.0 : -1.0;
    Vec3 out = axis * (sign * rules.dodgeSpeedXY) + across * dot(v, across);
    out.z = rules.dodgeSpeedZ;
    return out;
}

bool walkable(const MoveRules& rules, const BodyHit& hit) {
    return hit.fraction < 1 && !hit.startsInside && hit.normal.z >= rules.walkableFloorZ;
}

double levelDistance(const Vec3& a, const Vec3& b) { return length(flat(b - a)); }

/// A body coming to stand, from a fall or a climb.
void land(const MoveRules& rules, MoveState& s) {
    s.physics = Physics::Walking;
    s.airJumpsUsed = 0;
    s.coyoteLeft = 0;
    s.treadLeft = 0;
    if (s.dodge == DodgeState::Active) {
        s.velocity = s.velocity * rules.dodgeLandingKeep;
        s.dodge = DodgeState::Done;
        s.dodgeDoneTime = 0;
    }
}

/// UTA-0684: the share of a zone's current a walking or swimming body gains a
/// second (wind-jump at 60 fps, row 27; current-side). It is added after the
/// body's speed is held to its most, so a strong current carries it faster
/// than it can go by itself, and friction then wears it down again.
constexpr double CURRENT_PUSH = 25;

/// UTA-0090: a body coming into water, however it moved before. A dodge ends
/// there, and an air jump comes back, as on a floor.
void startSwimming(MoveState& s) {
    s.physics = Physics::Swimming;
    s.dodge = DodgeState::None;
    s.airJumpsUsed = 0;
    s.coyoteLeft = 0;
    s.treadLeft = 0;
}

/// UTA-0022: where a body at `at`, pushing along `push`, stands after
/// climbing the ledge in front of it. Nothing when no wall is within a
/// radius ahead, its top is more than mantleHeight above the feet, there is
/// no room above it, or no floor to stand on there.
std::optional<Vec3> ledgeAhead(const BodyWorld& world, const BodySize& size, const MoveRules& rules, const Vec3& at,
                               const Vec3& push) {
    const Vec3 reach = push * size.radius;
    const BodyHit wall = world.sweep(size, at, at + reach);
    if (wall.startsInside || wall.fraction >= 1 || walkable(rules, wall)) return std::nullopt;
    const Vec3 rise{0, 0, rules.mantleHeight};
    const BodyHit up = world.sweep(size, at, at + rise);
    if (up.startsInside) return std::nullopt;
    const Vec3 raised = at + rise * up.fraction;
    const BodyHit over = world.sweep(size, raised, raised + reach);
    if (over.startsInside || over.fraction < 1) return std::nullopt;
    const Vec3 ahead = raised + reach;
    const Vec3 drop{0, 0, at.z - ahead.z};
    const BodyHit down = world.sweep(size, ahead, ahead + drop);
    if (!walkable(rules, down)) return std::nullopt;
    const Vec3 top = ahead + drop * down.fraction;
    if (top.z <= at.z) return std::nullopt; // already above it: falling lands there
    return top;
}

/// UTA-0022: one tick of a climb, mantleSpeed * dt along it: straight up to
/// mantleTo's height, then level onto it, landing there. Anything in the way
/// stops the climb, and the body falls from where it stopped.
MoveState mantle(const BodyWorld& world, const BodySize& size, const MoveRules& rules, MoveState s, double dt) {
    s.velocity = {};
    double left = rules.mantleSpeed * dt;
    const Vec3 above{s.location.x, s.location.y, s.mantleTo.z};
    for (const Vec3& to : {above, s.mantleTo}) {
        const Vec3 way = to - s.location;
        const double distance = length(way);
        if (distance == 0) continue;
        const double part = std::min(1.0, left / distance);
        const BodyHit hit = world.sweep(size, s.location, s.location + way * part);
        if (hit.startsInside || hit.fraction < 1) {
            if (!hit.startsInside) s.location = s.location + way * (part * hit.fraction);
            s.physics = Physics::Falling;
            return s;
        }
        s.location = s.location + way * part;
        if (part < 1) return s;
        left -= distance;
    }
    land(rules, s);
    return s;
}

// UTA-0090: swimming, fitted to water.txt's recordings (spec SS 4.9).

bool inWater(const ZoneWorld* zones, const Vec3& point) {
    const ubundle::Zone* zone = zones != nullptr ? zones->zoneAt(point) : nullptr;
    return zone != nullptr && zone->water != 0;
}

/// How far along `from` to `to`, one of them in water and the other not, the
/// original takes the surface to be: it halves the move until under a unit is
/// left, then takes that bit's end on `to`'s side.
double surfaceShare(const ZoneWorld* zones, const Vec3& from, const Vec3& to) {
    const Vec3 way = to - from;
    const bool starts = inWater(zones, from);
    double before = 0, after = 1;
    for (const double whole = length(way); (after - before) * whole > 1;) {
        const double middle = (before + after) / 2;
        (inWater(zones, from + way * middle) == starts ? before : after) = middle;
    }
    return after;
}

/// Puts `s`, just moved from `start` across the surface in `dt`, at the
/// surface; returns the seconds of `dt` left from there.
double stopAtSurface(const BodyWorld& world, const BodySize& size, const ZoneWorld* zones, const Vec3& start,
                     MoveState& s, double dt) {
    const double share = surfaceShare(zones, start, s.location);
    if (share >= 1) return 0;
    const Vec3 back = (start - s.location) * (1 - share);
    const BodyHit hit = world.sweep(size, s.location, s.location + back);
    if (!hit.startsInside) s.location = s.location + back * hit.fraction;
    return dt * (1 - share);
}

/// The acceleration a swimmer's keys ask for: along the view, sideways, and
/// straight up or down; slow, no more than walking's.
Vec3 swimAcceleration(const MoveRules& rules, const MoveCommand& command, bool slow) {
    const Axes axes = axesOf(command.yaw);
    Vec3 view = axes.forward * core::cosineOf(command.pitch);
    view.z = core::sineOf(command.pitch);
    const double up = (command.jump ? 1.0 : 0.0) - (command.duck ? 1.0 : 0.0);
    const Vec3 asked = view * (command.forward * rules.swimForwardAccel) +
                       axes.right * (command.strafe * rules.swimSideAccel) + Vec3{0, 0, up * rules.swimSideAccel};
    const double most = rules.accelRate * (slow ? rules.walkingPct : 1.0), l = length(asked);
    return l > most ? asked * (most / l) : asked;
}

/// Swimming's new velocity. Fluid friction always acts; with no key held it
/// acts twice, and with one held the velocity also turns towards the push.
/// The second braking, and the turn, take no friction below 1 (thin-water).
/// Slow, a speed past walkingPct of the most is braked, not cut.
Vec3 swimVelocity(const MoveRules& rules, const Vec3& old, const Vec3& acceleration, bool slow, double dt) {
    const double friction = rules.fluidFriction * dt;
    const double turning = std::max(1.0, rules.fluidFriction) * dt;
    const Vec3 sink = rules.gravity * ((1 - rules.buoyancy) * dt);
    const double push = length(acceleration);
    Vec3 v = old;
    if (push == 0) {
        v = v * ((1 - turning) * (1 - friction)) + sink;
        const double drift = length(v);
        return drift > rules.waterSpeed ? v * (rules.waterSpeed / drift) : v; // current-strong
    }
    v = v - (v - acceleration * (length(v) / push)) * turning;
    v = v * (1 - friction) + acceleration * dt + sink;
    const double speed = length(v), slowest = rules.waterSpeed * rules.walkingPct;
    double kept = speed;
    if (slow && speed > slowest) kept = std::max(slowest, speed * (1 - 2 * friction));
    kept = std::min(kept, rules.waterSpeed);
    return speed > 0 ? v * (kept / speed) : v;
}

/// Whether a body pushing up and forward at the surface leaps out of the
/// water: Pawn.CheckWaterJump. A wall stands within a radius ahead, and over
/// it, a little above a step up from the centre, the way is open.
bool waterJump(const BodyWorld& world, const BodySize& size, const MoveRules& rules, const Vec3& at,
               const MoveCommand& command, const Vec3& acceleration) {
    constexpr std::int32_t LOOKING_UP = 2048;
    const Vec3 ahead = axesOf(command.yaw).forward;
    if (command.forward <= 0 || (acceleration.z <= 0 && command.pitch <= LOOKING_UP)) return false;
    const BodyHit wall = world.sweep(size, at, at + ahead * size.radius);
    if (wall.startsInside || wall.fraction >= 1) return false;
    // The original's second look is a line. A body as thin as a line would be
    // a special case for the sweep; one a unit across reads the same ledge.
    const BodySize thin{0.5, 0.5};
    const Vec3 over = at + Vec3{0, 0, 1.1 * rules.maxStepHeight};
    const BodyHit gap = world.sweep(thin, over, over + ahead * (2 * size.radius));
    return !gap.startsInside && gap.fraction >= 1;
}

/// PlayerSwimming's leap: `330 + 2 * CollisionRadius`.
double waterJumpZ(const BodySize& size) { return 330 + 2 * size.radius; }

/// Where a body stopped short of `delta` from `start`, at `end`, gets to by
/// rising a step, moving and coming back down; `end` where that is no further.
Vec3 steppedUp(const BodyWorld& world, const BodySize& size, const MoveRules& rules, const Vec3& start,
               const Vec3& end, const Vec3& delta) {
    const Vec3 rise{0, 0, rules.maxStepHeight + rules.extraStepHeight};
    const Vec3 raised = start + rise * world.sweep(size, start, start + rise).fraction;
    const BodyMove high = world.slide(size, raised, delta);
    const Vec3 drop = Vec3{0, 0, start.z - raised.z};
    const BodyHit down = world.sweep(size, high.end, high.end + drop);
    const bool lands = !down.startsInside && (down.fraction >= 1 || walkable(rules, down));
    if (lands && levelDistance(start, high.end) > levelDistance(start, end) + SKIN)
        return high.end + drop * down.fraction;
    return end;
}

/// Swimming for one tick. Out of the water, the body falls for what is left
/// of the tick, which this returns in `left`, or leaps.
MoveState swim(const BodyWorld& world, const BodySize& size, const MoveRules& rules, MoveState s,
               const MoveCommand& command, const ZoneWorld* zones, double dt, double& left) {
    left = 0;
    const bool slow = command.walk || command.duck;
    const Vec3 acceleration = swimAcceleration(rules, command, slow);
    Vec3 v = swimVelocity(rules, s.velocity, acceleration, slow, dt) + rules.current * (CURRENT_PUSH * dt);
    const Vec3 start = s.location, delta = v * dt;
    const BodyMove move = world.slide(size, start, delta);
    s.velocity = v;
    if (!move.hits.empty() && move.hits.front().startsInside) return s;
    s.location = move.end;
    for (const BodyHit& hit : move.hits) {
        if (hit.fraction >= 1) continue;
        const double into = dot(v, hit.normal);
        if (into < 0) v = v - hit.normal * into;
    }
    // Stairs out of a pool: a step up, as walking takes one.
    if (levelDistance(start, move.end) < length(flat(delta)) - SKIN / 8)
        s.location = steppedUp(world, size, rules, start, move.end, delta);
    s.velocity = s.location != move.end ? flat(s.velocity) : v;
    if (inWater(zones, s.location)) return s;

    s.physics = Physics::Falling;
    if (waterJump(world, size, rules, s.location, command, acceleration)) {
        s.velocity.z = waterJumpZ(size);
        return s;
    }
    left = stopAtSurface(world, size, zones, start, s, dt);
    // A slow rise is made one height, so a body at the surface bobs evenly.
    constexpr double BREACH = 160, BOB = 40, BOB_SHARE = 0.4;
    if (s.velocity.z > 0 && s.velocity.z < BREACH) s.velocity.z = BOB + BOB_SHARE * length(flat(s.velocity));
    s.treadLeft = rules.treadTime;
    return s;
}

/// Falling for one tick from `s`, whose velocity already holds any jump or
/// dodge. Moves by the mean of the old and new velocity, as the original
/// does. A body that falls into water swims for the rest of the tick, which
/// this returns in `left`.
MoveState fall(const BodyWorld& world, const BodySize& size, const MoveRules& rules, MoveState s,
               const Vec3& push, const ZoneWorld* zones, double dt, double& left) {
    left = 0;
    // UTA-0090: water about the feet slows a body coming down into it.
    const Vec3 feet = s.location - Vec3{0, 0, size.halfHeight};
    if (s.velocity.z < 0 && inWater(zones, feet))
        s.velocity = s.velocity * (1 - 2 * rulesAt(rules, zones, feet).fluidFriction * dt);
    const Vec3 start = s.location;
    const Vec3 old = s.velocity;
    Vec3 v = airVelocity(rules, old, push, dt);
    v.z = old.z;
    v = v + rules.gravity * dt;
    // UTA-0684: wind carries a falling body beside its own velocity.
    const BodyMove move = world.slide(size, s.location, (old + v) * (0.5 * dt) + rules.current * dt);
    // UTA-0684: the zone's top speed holds from the next tick on (fall-capped).
    if (const double speed = length(v); speed > rules.terminalVelocity) v = v * (rules.terminalVelocity / speed);
    if (!move.hits.empty() && move.hits.front().startsInside) {
        s.velocity = v;
        return s;
    }
    bool landed = false;
    for (const BodyHit& hit : move.hits) {
        if (hit.fraction >= 1) continue;
        if (walkable(rules, hit)) {
            landed = true;
        } else {
            // Nothing keeps pushing into what stopped it.
            const double into = dot(v, hit.normal);
            if (into < 0) v = v - hit.normal * into;
        }
    }
    s.location = move.end;
    s.velocity = v;
    if (inWater(zones, s.location)) { // however hard, water is no landing
        left = stopAtSurface(world, size, zones, start, s, dt);
        // As swim's bob: a gentle fall is made one depth.
        constexpr double PLUNGE = -160, DIP = -80, DIP_SHARE = 0.7;
        if (s.velocity.z < 0 && s.velocity.z > PLUNGE)
            s.velocity.z = DIP - DIP_SHARE * length(flat(s.velocity));
        startSwimming(s);
        return s;
    }
    if (landed) {
        s.landedZ = v.z;
        land(rules, s);
    }
    return s;
}

/// Walking for one tick: along the floor, up a step if a wall stops it, then
/// down to the floor; no floor in reach starts a fall with the velocity kept.
MoveState walk(const BodyWorld& world, const BodySize& size, const MoveRules& rules, MoveState s,
               const Vec3& push, bool slow, double dt) {
    const Vec3 v = walkingVelocity(rules, s.velocity, push, slow, dt) + flat(rules.current) * (CURRENT_PUSH * dt);
    const Vec3 start = s.location;
    const Vec3 delta = v * dt;
    const BodyMove plain = world.slide(size, start, delta);
    if (!plain.hits.empty() && plain.hits.front().startsInside) {
        s.velocity = v;
        return s;
    }
    Vec3 end = plain.end;
    // Short of the whole move: a wall, or a lip of floor the body's rim
    // catches edge-on, which a slide along it cannot pass.
    const bool blocked = levelDistance(start, end) < length(flat(delta)) - SKIN / 8;
    // Meeting nothing on a step's way down, the floor probe below finds the
    // floor, or starts a fall.
    if (blocked) end = steppedUp(world, size, rules, start, end, delta);

    s.velocity = v;
    // Stopped short, the velocity is what the body managed (spec SS 4.4).
    if (blocked && dt > 0) s.velocity = flat(end - start) * (1.0 / dt);

    const Vec3 reach{0, 0, -rules.maxStepHeight};
    BodyHit floor = world.sweep(size, end, end + reach);
    if (floor.fraction < 1 && !floor.startsInside && !walkable(rules, floor)) {
        // A wall whose foot leans out stops the probe before the floor under
        // a body walking beside it: step SKIN off the wall and look again.
        // A normal with no level part points off no wall: no step (UTA-0550).
        const Vec3 off = flat(floor.normal);
        const double offLength = length(off);
        if (offLength > 1e-9) {
            const Vec3 nudged = end + off * (SKIN / offLength);
            const BodyHit again = world.sweep(size, nudged, nudged + reach);
            if (walkable(rules, again)) {
                end = nudged;
                floor = again;
            }
        }
    }
    s.location = end;
    if (walkable(rules, floor)) {
        s.location = end + reach * floor.fraction;
    } else if (!floor.startsInside) {
        s.physics = Physics::Falling;
        s.coyoteLeft = rules.coyoteTime;
    }
    return s;
}

} // namespace

MoveRules rulesAt(const MoveRules& rules, const ZoneWorld* zones, const Vec3& at) {
    MoveRules here = rules;
    if (const ubundle::Zone* zone = zones != nullptr ? zones->zoneAt(at) : nullptr) {
        here.gravity = {zone->gravity[0], zone->gravity[1], zone->gravity[2]};
        here.groundFriction = zone->groundFriction;
        here.fluidFriction = zone->fluidFriction;
        here.current = {zone->velocity[0], zone->velocity[1], zone->velocity[2]};
        here.terminalVelocity = zone->terminalVelocity;
    }
    return here;
}

MoveState tick(const BodyWorld& world, const BodySize& size, const MoveRules& rules, const MoveState& state,
               const MoveCommand& command, double dt, const ZoneWorld* zones) {
    MoveState s = state;
    s.landedZ = 0;
    // UTA-0090: where a body is decides whether it swims, so one put in or
    // out of water by a walk, a teleporter or a spawn is right on its next tick.
    if (inWater(zones, s.location)) {
        if (s.physics != Physics::Swimming) startSwimming(s);
    } else if (s.physics == Physics::Swimming) {
        s.physics = Physics::Falling;
    }
    const bool jumpPressed = command.jump && !state.jumpHeld;
    s.jumpHeld = command.jump;

    if (s.dodge == DodgeState::Done) {
        s.dodgeDoneTime += dt;
        if (s.dodgeDoneTime > rules.dodgeDoneTime) s.dodge = DodgeState::None;
    }

    if (s.physics == Physics::Mantling) return mantle(world, size, rules, s, dt);

    const Vec3 push = pushOf(command);
    if (s.physics == Physics::Walking) {
        // UTA-0017 SS 4.5: as in the original, a ducking body does not dodge.
        if (command.dodge != DodgeDir::None && !command.duck && s.dodge == DodgeState::None) {
            s.velocity = dodgeVelocity(rules, s.velocity, command.dodge, command.yaw);
            s.physics = Physics::Falling;
            s.dodge = DodgeState::Active;
        } else if (jumpPressed) {
            s.velocity = flat(s.velocity);
            s.velocity.z = rules.jumpZ;
            s.physics = Physics::Falling;
        }
    } else if (s.physics == Physics::Falling) {
        if (s.treadLeft > 0) {
            // UTA-0090: PlayerSwimming, bobbed out of the water.
            const Vec3 acceleration = swimAcceleration(rules, command, command.walk || command.duck);
            if (waterJump(world, size, rules, s.location, command, acceleration)) {
                s.velocity.z = waterJumpZ(size);
                s.treadLeft = 0;
            }
            s.treadLeft = std::max(0.0, s.treadLeft - dt);
        } else if (jumpPressed && s.coyoteLeft > 0) {
            // UTA-0022: just off a ledge, a jump as from the floor.
            s.velocity.z = rules.jumpZ;
            s.coyoteLeft = 0;
        } else if (jumpPressed && s.airJumpsUsed < rules.airJumps) {
            // The same rise as a jump from the floor, whatever the fall's speed.
            s.velocity.z = rules.jumpZ;
            ++s.airJumpsUsed;
        }
        s.coyoteLeft = std::max(0.0, s.coyoteLeft - dt);
    }
    if (s.physics == Physics::Falling || s.physics == Physics::Swimming) {
        if (s.physics == Physics::Falling && rules.mantleHeight > 0 && command.jump && push != Vec3{}) {
            if (const std::optional<Vec3> top = ledgeAhead(world, size, rules, s.location, push)) {
                s.physics = Physics::Mantling;
                s.mantleTo = *top;
                s.coyoteLeft = 0;
                return mantle(world, size, rules, s, dt);
            }
        }
        // Each crossing of the surface moves on with the rest of the tick;
        // the original gives up after as many, or with no more than LEAST_LEFT
        // of it to go (swim-surface at 60 fps, row 14: 0.0093 dropped).
        constexpr int MOST_CROSSINGS = 8;
        constexpr double LEAST_LEFT = 0.01;
        double left = dt;
        for (int i = 0; i < MOST_CROSSINGS && (i == 0 || left > LEAST_LEFT); ++i) {
            const double part = left;
            const MoveRules here = rulesAt(rules, zones, s.location);
            s = s.physics == Physics::Swimming ? swim(world, size, here, s, command, zones, part, left)
                                               : fall(world, size, here, s, push, zones, part, left);
        }
        return s;
    }
    return walk(world, size, rulesAt(rules, zones, s.location), s, push, command.walk || command.duck, dt);
}

MoveState push(const MoveState& state, const Vec3& velocity) {
    MoveState s = state;
    Vec3 added = velocity;
    // Pawn.AddVelocity: a body already rising fast gains half the lift.
    if (s.velocity.z > PUSH_FAST_RISE && added.z > 0) added.z *= 0.5;
    s.velocity = s.velocity + added;
    if (s.physics == Physics::Swimming) return s;
    s.physics = Physics::Falling;
    s.coyoteLeft = 0;
    return s;
}

std::optional<Landing> projectLanding(const BodyWorld& world, const BodySize& size, const MoveRules& rules,
                                      const MoveState& state, const MoveCommand& command, double dt, int maxTicks,
                                      const ZoneWorld* zones) {
    if (state.physics != Physics::Falling) return std::nullopt;
    MoveCommand held = command;
    held.jump = false; // starts no jump, so no air jump is assumed
    held.dodge = DodgeDir::None;
    MoveState s = state;
    for (int ticks = 1; ticks <= maxTicks; ++ticks) {
        s = tick(world, size, rules, s, held, dt, zones);
        if (s.physics == Physics::Swimming) return std::nullopt;
        if (s.physics == Physics::Walking) return Landing{s.location, ticks};
    }
    return std::nullopt;
}

DodgeDir DoubleTap::update(const DirectionKeys& held, double dt, bool ready) noexcept {
    const DirectionKeys was = was_;
    was_ = held;
    if (!ready) {
        pending_ = DodgeDir::None;
        return DodgeDir::None;
    }
    if (pending_ != DodgeDir::None) {
        left_ -= dt;
        if (left_ < 0) pending_ = DodgeDir::None;
    }
    const auto pressed = [](bool now, bool before) { return now && !before; };
    DodgeDir press = DodgeDir::None;
    if (pressed(held.forward, was.forward)) press = DodgeDir::Forward;
    else if (pressed(held.back, was.back)) press = DodgeDir::Back;
    else if (pressed(held.left, was.left)) press = DodgeDir::Left;
    else if (pressed(held.right, was.right)) press = DodgeDir::Right;
    if (press == DodgeDir::None) return DodgeDir::None;
    if (press == pending_) {
        pending_ = DodgeDir::None;
        return press;
    }
    pending_ = press;
    left_ = clickTime_;
    return DodgeDir::None;
}

} // namespace uta::uworld
