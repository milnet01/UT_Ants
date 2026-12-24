// The firing archetypes -- docs/specs/UTA-0019-weapon-set.md SS 4.4. Each
// takes every number a weapon file sets from the mode it is given, so INV-4
// holds. The constants here are numbers the original scripts fix in code
// (flak places, fan and cluster shapes, the disc's knock), which no file sets.

#include "ugame/Fire.h"

#include "core/Angles.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace uta::ugame {

Vec3 aimOf(std::int32_t yaw, std::int32_t pitch) {
    const double level = core::cosineOf(pitch);
    return {level * core::cosineOf(yaw), level * core::sineOf(yaw), core::sineOf(pitch)};
}

double entersCylinder(const Vec3& from, const Vec3& to, const Vec3& centre, double radius, double halfHeight) {
    constexpr double MISS = 2;
    const Vec3 d = to - from;
    double enter = 0, leave = 1;
    // Between the cylinder's top and bottom.
    if (d.z == 0) {
        if (from.z < centre.z - halfHeight || from.z > centre.z + halfHeight) return MISS;
    } else {
        double a = (centre.z - halfHeight - from.z) / d.z, b = (centre.z + halfHeight - from.z) / d.z;
        if (a > b) std::swap(a, b);
        enter = std::max(enter, a);
        leave = std::min(leave, b);
    }
    // Within its radius of the axis, seen from above.
    const double px = from.x - centre.x, py = from.y - centre.y;
    const double qa = d.x * d.x + d.y * d.y;
    const double qc = px * px + py * py - radius * radius;
    if (qa == 0) {
        if (qc > 0) return MISS;
    } else {
        const double qb = 2 * (px * d.x + py * d.y);
        const double disc = qb * qb - 4 * qa * qc;
        if (disc < 0) return MISS;
        const double root = std::sqrt(disc); // correctly rounded: allowed (design rule 9)
        enter = std::max(enter, (-qb - root) / (2 * qa));
        leave = std::min(leave, (-qb + root) / (2 * qa));
    }
    return enter <= leave ? enter : MISS;
}

namespace detail {

namespace {
/// ImpactHammer.Firing: how far ahead a held, charged hammer feels for a body.
constexpr double HAMMER_TOUCH = 25;
/// UPrimitive::LineCheck: a trace meets a body this much of the trace's own
/// length early (recorded: 0.18 on the hammer's 180).
constexpr double HIT_EARLY = 0.001;
/// Seconds since its last touch, for a beam that has touched no body yet.
constexpr double BEAM_NEVER_HIT = 1e9;
} // namespace

Axes axesOf(std::int32_t yaw, std::int32_t pitch) {
    const double sy = core::sineOf(yaw), cy = core::cosineOf(yaw);
    const double sp = core::sineOf(pitch), cp = core::cosineOf(pitch);
    return {.forward = {cp * cy, cp * sy, sp}, .right = {-sy, cy, 0}, .up = {-sp * cy, -sp * sy, cp}};
}

std::uint64_t draw(Game& game) {
    std::uint64_t z = (game.random += 0x9E3779B97F4A7C15u);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9u;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBu;
    return z ^ (z >> 31);
}

std::int32_t spreadDraw(Game& game, std::uint32_t spread) {
    if (spread == 0) return 0;
    const std::uint64_t span = 2 * std::uint64_t{spread} + 1;
    return static_cast<std::int32_t>(draw(game) % span) - static_cast<std::int32_t>(spread);
}

Vec3 spreadAim(Game& game, std::int32_t yaw, std::int32_t pitch, std::uint32_t spread) {
    const std::int32_t yawOff = spreadDraw(game, spread);
    const std::int32_t pitchOff = spreadDraw(game, spread);
    return aimOf(yaw + yawOff, pitch + pitchOff);
}

double rangeDraw(Game& game, double range) {
    if (range == 0) return 0;
    // 53 bits as a fraction in [0, 1): exact, so the same on every compiler.
    const double unit = static_cast<double>(draw(game) >> 11) * 0x1p-53;
    return range * (2 * unit - 1);
}

Vec3 eyeOf(const Body& body) { return body.move.location + Vec3{0, 0, body.eyeHeight}; }

Vec3 startOf(const Body& body, const FireMode& mode, bool second) {
    const auto [forward, right, up] = axesOf(body.yaw, body.pitch);
    // PulseGun.ProjectileFire: each shot of a hold starts a turn further
    // round a circle about the offset, the first straight above it.
    const auto turned = static_cast<std::int32_t>(mode.spiralTurn * body.burst);
    const double across = (second ? -mode.offset[1] : mode.offset[1]) - core::sineOf(turned) * mode.spiralRadius;
    const double above = mode.offset[2] + core::cosineOf(turned) * mode.spiralRadius;
    return eyeOf(body) + forward * mode.offset[0] + right * across + up * above;
}

void launch(Tick& tick, std::uint32_t kind, int owner, const Vec3& at, std::int32_t yaw, std::int32_t pitch,
            const Vec3& firerVelocity, double damageScale, double speedScale) {
    const Projectile& projectile = tick.set.projectiles[kind];
    const std::int32_t yawTurn = spreadDraw(tick.game, projectile.turnRandom);
    const std::int32_t pitchTurn = spreadDraw(tick.game, projectile.turnRandom);
    const Vec3 direction = aimOf(yaw + yawTurn, pitch + pitchTurn);
    const double speed = projectile.speed + rangeDraw(tick.game, projectile.speedRandom);
    const double lifetime = projectile.lifetime + rangeDraw(tick.game, projectile.lifetimeRandom);
    Vec3 velocity = direction * speed + direction * (uworld::dot(firerVelocity, direction) * projectile.inherit);
    velocity.z += projectile.lift;
    velocity = velocity * speedScale;
    tick.spawned.push_back(Shot{.kind = kind, .owner = owner, .location = at, .velocity = velocity, .previous = at,
                                .acceleration = direction * projectile.acceleration, .yaw = yaw, .pitch = pitch,
                                .lifetime = lifetime,
                                .damageScale = damageScale});
}

bool isTarget(const Projectile& kind) { return kind.strike == Strike::Settle && kind.mass > 0; }

bool canBeHit(const Projectile& kind) { return isTarget(kind) || kind.shotDownRadius > 0; }

double halfHeightOf(const Projectile& kind) { return kind.halfHeight > 0 ? kind.halfHeight : kind.radius; }

/// TranslocatorTarget.TakeDamage: a knocked disc rises at least this share of its speed.
constexpr double DISC_KNOCK_UP = 0.7;

void knockDisc(Tick& tick, int shot, double damage, const Vec3& momentum) {
    Shot& disc = tick.game.shots[static_cast<std::size_t>(shot)];
    const Projectile& kind = tick.set.projectiles[disc.kind];
    disc.stuck = false;
    disc.velocity = momentum * (1 / kind.mass);
    disc.velocity.z = std::max(disc.velocity.z, DISC_KNOCK_UP * uworld::length(disc.velocity));
    disc.disruption += std::trunc(damage);
}

void hurtShot(Tick& tick, int shot, double damage, const Vec3& at) {
    const Shot& shell = tick.game.shots[static_cast<std::size_t>(shot)];
    const Projectile& kind = tick.set.projectiles[shell.kind];
    // TakeDamage's damage is an int.
    if (std::trunc(damage) <= kind.shotDown) return;
    tick.shotGone[static_cast<std::size_t>(shot)] = true;
    splash(tick, at, kind.damage * shell.damageScale, kind.momentum * shell.damageScale, kind.shotDownRadius,
           shell.owner);
    tick.game.events.push_back(Event{Event::Kind::Explosion, shell.location, shell.location, kind.shotDownRadius, kind.look});
    tick.game.cues.push_back(Cue{Cue::Kind::Explode, shell.owner, shell.kind, -1, shell.location});
}

SegmentHit traceSegment(const Tick& tick, const Vec3& from, const Vec3& to, int ignore, bool shots) {
    SegmentHit first;
    const uworld::BodyHit level = tick.world.trace(from, to);
    if (level.fraction < 1 || level.startsInside) {
        first.fraction = level.fraction;
        first.normal = level.normal;
        first.surface = true;
    }
    const std::vector<Body>& bodies = tick.game.bodies;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        if (static_cast<int>(i) == ignore || !bodies[i].alive()) continue;
        const double at = entersCylinder(from, to, bodies[i].move.location, bodies[i].size.radius,
                                         bodies[i].size.halfHeight);
        if (at < first.fraction) first = SegmentHit{at, static_cast<int>(i), -1, {}, false};
    }
    if (shots) {
        const std::vector<Shot>& flying = tick.game.shots;
        for (std::size_t i = 0; i < flying.size(); ++i) {
            if (tick.shotGone[i]) continue;
            const Projectile& kind = tick.set.projectiles[flying[i].kind];
            if (kind.combo.empty() && !canBeHit(kind)) continue;
            const double at = entersCylinder(from, to, flying[i].location, kind.radius, halfHeightOf(kind));
            if (at < first.fraction) first = SegmentHit{at, -1, static_cast<int>(i), {}, false};
        }
    }
    return first;
}

namespace {

/// How far short of a blast a sight line may meet the level and still see it:
/// a shot that struck a surface blasts on it, not off it.
constexpr double SIGHT_SLACK = 1;

/// Whether a blast at `at` of `radius` meets a target at `target`, as
/// HurtRadius's VisibleCollidingActors does: the target's own radius `own`
/// comes within the blast's, and nothing solid is between them.
bool blastMeets(const Tick& tick, const Vec3& at, double radius, const Vec3& target, double own) {
    const double distance = uworld::length(target - at);
    if (distance >= radius + own) return false;
    const uworld::BodyHit line = tick.world.trace(target, at);
    return !line.startsInside && line.fraction * distance >= distance - SIGHT_SLACK;
}

} // namespace

void splash(Tick& tick, const Vec3& at, double damage, double momentum, double radius, int instigator,
            double upMax) {
    if (radius <= 0) return;
    const std::vector<Body>& bodies = tick.game.bodies;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        if (!bodies[i].alive()) continue;
        if (!blastMeets(tick, at, radius, bodies[i].move.location, bodies[i].size.radius)) continue;
        const Vec3 away = bodies[i].move.location - at;
        const double distance = uworld::length(away);
        const double scale = 1 - std::max(0.0, (distance - bodies[i].size.radius) / radius);
        Vec3 direction = distance > 0 ? away * (1 / distance) : Vec3{0, 0, 1};
        direction.z = std::min(direction.z, upMax);
        tick.owed.push_back(Owed{static_cast<int>(i), damage * scale, direction * (momentum * scale), instigator});
    }
    // HurtRadius reaches every actor, a disc (SS 4.10) and a shell that can
    // be shot down (SS 4.11) too. Shots fired this tick are not in the
    // game's list yet, so a blast cannot meet them.
    for (std::size_t i = 0; i < tick.game.shots.size(); ++i) {
        const Projectile& kind = tick.set.projectiles[tick.game.shots[i].kind];
        if (tick.shotGone[i] || !canBeHit(kind)) continue;
        if (!blastMeets(tick, at, radius, tick.game.shots[i].location, kind.radius)) continue;
        const Vec3 away = tick.game.shots[i].location - at;
        const double distance = uworld::length(away);
        const double scale = 1 - std::max(0.0, (distance - kind.radius) / radius);
        Vec3 direction = distance > 0 ? away * (1 / distance) : Vec3{0, 0, 1};
        if (isTarget(kind)) {
            direction.z = std::min(direction.z, upMax);
            knockDisc(tick, static_cast<int>(i), damage * scale, direction * (momentum * scale));
        } else {
            // HurtRadius's HitLocation: in from the shell's centre, towards the blast.
            const Vec3 hitAt = tick.game.shots[i].location - direction * (0.5 * (halfHeightOf(kind) + kind.radius));
            hurtShot(tick, static_cast<int>(i), damage * scale, hitAt);
        }
    }
}

void setOffCombo(Tick& tick, int shot, int instigator) {
    const Shot& ball = tick.game.shots[static_cast<std::size_t>(shot)];
    const Combo& combo = *tick.set.combo(tick.set.projectiles[ball.kind].combo);
    tick.shotGone[static_cast<std::size_t>(shot)] = true;
    splash(tick, ball.location, combo.damage, combo.momentum, combo.splashRadius, instigator);
    tick.game.events.push_back(Event{Event::Kind::Combo, ball.location, ball.location, combo.splashRadius, combo.look});
    tick.game.cues.push_back(Cue{Cue::Kind::Combo, instigator, static_cast<std::uint32_t>(&combo - tick.set.combos.data()),
                                 -1, ball.location});
}

namespace {

// SS 4.9's rocket and grenade launch, UT_Eightball's FireRockets state. Its
// angle steps by 1.0484 rad a projectile, summed as a 32-bit float; the
// sines and cosines of those sums are fixed here so no platform maths runs
// (INV-5).
constexpr std::array<double, 6> FAN_ANGLE{0.0, 1.0484000444412231, 2.0968000888824463,
                                          3.145200252532959, 4.193600177764893, 5.242000102996826};
constexpr std::array<double, 6> FAN_SIN{0.0, 0.8666260241298891, 0.8648204071720624,
                                        -0.0036075911178256744, -0.8684203629068389, -0.8630035957557444};
constexpr std::array<double, 6> FAN_COS{1.0, 0.4989582490557911, -0.5020813313983583,
                                        -0.9999934926219903, -0.4958286733225039, 0.5051977768286948};
constexpr double FAN_RADIUS = 4;      ///< rockets' circle
constexpr double CLUSTER_RADIUS = 7;  ///< grenades' circle
constexpr double FAN_STEP = 600;      ///< yaw per radian of the angle
constexpr double FAN_BACK = 4;        ///< each starts up to this far behind, at random
constexpr double FAN_SPEED = 0.1;     ///< a rocket after the first: speed x 1 +- this, at random
constexpr std::uint32_t CLUSTER_TURN = 750; ///< a grenade of several: pitch, yaw and roll each turned up to this

/// UT_FlakCannon.Fire: where each chunk starts from the start, to the right
/// and up. Chunks past the eighth go round again.
constexpr std::array<std::array<double, 2>, 8> FLAK_PLACES{{{0, 0}, {0, -1}, {2, 1}, {-1, 0},
                                                            {2, -1}, {0, 0}, {1, -1}, {2, 1}}};

/// UT99's `V >> R`: `v` turned from the frame of `pitch`, `yaw` and `roll`
/// into the world's, as GetAxes builds it.
Vec3 turned(const Vec3& v, std::int32_t pitch, std::int32_t yaw, std::int32_t roll) {
    const double sp = core::sineOf(pitch), cp = core::cosineOf(pitch);
    const double sy = core::sineOf(yaw), cy = core::cosineOf(yaw);
    const double sr = core::sineOf(roll), cr = core::cosineOf(roll);
    const Vec3 x{cp * cy, cp * sy, sp};
    const Vec3 y{sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, -sr * cp};
    const Vec3 z{-(cr * sp * cy + sr * sy), -(cr * sp * sy - sr * cy), cr * cp};
    return x * v.x + y * v.y + z * v.z;
}

/// `mode`'s cone for `body`'s next shot: widened by each shot of the hold so
/// far (Enforcer.AltFiring's AltAccuracy), to its most. A doubled weapon's
/// guns both take the double spread (Enforcer.TraceFire widens either while
/// the other is carried); each grows by its own shots.
std::uint32_t spreadOf(const Body& body, const FireMode& mode, bool second) {
    const bool doubled = body.weapons[static_cast<std::size_t>(body.weapon)].doubled;
    const std::uint32_t spread = doubled ? mode.doubleSpread : mode.spread;
    const std::uint32_t grow = doubled ? mode.doubleSpreadGrow : mode.spreadGrow;
    if (grow == 0) return spread;
    const std::uint64_t grown = spread + std::uint64_t{grow} * (second ? body.secondBurst : body.burst);
    return static_cast<std::uint32_t>(std::min<std::uint64_t>(grown, doubled ? mode.doubleSpreadMax : mode.spreadMax));
}

/// `count` projectiles of `kind` from `body`'s `start`, by `mode`'s rule.
void launchAll(Tick& tick, int index, const FireMode& mode, std::uint32_t kind, std::uint32_t count,
               const Vec3& start, double damageScale, bool second) {
    const Body& body = tick.game.bodies[static_cast<std::size_t>(index)];
    if (mode.rule == FireRule::None) {
        const std::uint32_t spread = spreadOf(body, mode, second);
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::int32_t yawOff = spreadDraw(tick.game, spread);
            const std::int32_t pitchOff = spreadDraw(tick.game, spread);
            launch(tick, kind, index, start, body.yaw + yawOff, body.pitch + pitchOff, body.move.velocity,
                   damageScale, 1);
        }
        return;
    }
    const auto [forward, right, up] = axesOf(body.yaw, body.pitch);
    if (mode.rule == FireRule::FlakSpread) {
        for (std::uint32_t i = 0; i < count; ++i) {
            const auto& place = FLAK_PLACES[i % FLAK_PLACES.size()];
            launch(tick, kind, index, start + right * place[0] + up * place[1], body.yaw, body.pitch,
                   body.move.velocity, damageScale, 1);
        }
        return;
    }
    // UT_Eightball: one alone leaves from the start along the aim; several
    // leave around a circle, shifted 7.5 right and 7 down.
    const bool several = count > 1;
    const double radius = mode.rule == FireRule::RocketFan ? FAN_RADIUS : CLUSTER_RADIUS;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t step = i % FAN_ANGLE.size();
        Vec3 at = start;
        if (several) {
            const double back = FAN_BACK * (rangeDraw(tick.game, 0.5) + 0.5);
            at = start - right * (FAN_SIN[step] * radius - 7.5) + up * (FAN_COS[step] * radius - 7) - forward * back;
        }
        if (mode.rule == FireRule::RocketFan) {
            // Left of the aim for the first three, right for the last two;
            // the fourth along it. The sum truncates to a whole angle.
            const double angle = FAN_ANGLE[step];
            double yaw = body.yaw;
            if (angle > 0 && angle < 3) yaw = body.yaw - angle * FAN_STEP;
            else if (angle > 3.5) yaw = body.yaw + (angle - 3) * FAN_STEP;
            const double speedScale = i > 0 ? 1 + rangeDraw(tick.game, FAN_SPEED) : 1;
            launch(tick, kind, index, at, static_cast<std::int32_t>(yaw), body.pitch, body.move.velocity, damageScale,
                   speedScale);
        } else {
            launch(tick, kind, index, at, body.yaw, body.pitch, body.move.velocity, damageScale, 1);
            if (several) {
                const std::int32_t pitch = spreadDraw(tick.game, CLUSTER_TURN);
                const std::int32_t yaw = spreadDraw(tick.game, CLUSTER_TURN);
                const std::int32_t roll = spreadDraw(tick.game, CLUSTER_TURN);
                Shot& shot = tick.spawned.back();
                shot.velocity = turned(shot.velocity, pitch, yaw, roll);
            }
        }
    }
}

/// What a hit on a body costs it: damage and momentum along the shot.
void hitBody(Tick& tick, int body, int instigator, const Vec3& from, const Vec3& to, double damage,
             double momentum) {
    const Vec3 direction = to - from;
    const double length = uworld::length(direction);
    const Vec3 unitDir = length > 0 ? direction * (1 / length) : Vec3{};
    tick.owed.push_back(Owed{body, damage, unitDir * momentum, instigator});
}

/// An instant hit's damage and momentum on `body`: a head's where the mode
/// has one and the hit is above the set's head height, else its own with
/// the random part drawn and a chance of a bigger push (SS 4.9).
void instantHit(Tick& tick, int body, int instigator, const Vec3& from, const Vec3& to, double fraction,
                const FireMode& mode, double scale) {
    const Body& target = tick.game.bodies[static_cast<std::size_t>(body)];
    const double atZ = from.z + (to.z - from.z) * fraction;
    double damage = mode.damage, momentum = mode.momentum;
    if (mode.headDamage && atZ - target.move.location.z > tick.set.headHeight * target.size.halfHeight) {
        damage = *mode.headDamage;
        momentum = mode.headMomentum;
    } else {
        if (mode.damageRandom > 0) damage += static_cast<double>(draw(tick.game) % (mode.damageRandom + 1u));
        if (mode.pushChance > 0 && rangeDraw(tick.game, 0.5) + 0.5 < mode.pushChance) momentum *= mode.pushScale;
    }
    hitBody(tick, body, instigator, from, to, damage * scale, momentum * scale);
}

/// Where a melee's trace ends: its range along the aim from where it starts,
/// or from the firer's centre (ChainSaw: `Owner.Location + Range * aim`).
Vec3 meleeEnd(const Body& body, const FireMode& mode, const Vec3& start) {
    return (mode.rangeFromBody ? body.move.location : start) + aimOf(body.yaw, body.pitch) * mode.range;
}

/// ImpactHammer.TraceAltFire's push aside, from VisibleCollidingActors: each
/// shot in flight within `deflectRadius` of `body`'s centre, in sight of it
/// and inside the cone about the aim, is turned along the firer's right, to
/// the side it already heads, harder the nearer it is; its speed is kept.
void deflect(Tick& tick, const Body& body, const FireMode& mode) {
    const Vec3 aim = aimOf(body.yaw, body.pitch);
    const Vec3 right = axesOf(body.yaw, body.pitch).right;
    for (std::size_t i = 0; i < tick.game.shots.size(); ++i) {
        Shot& shot = tick.game.shots[i];
        if (shot.stuck || tick.shotGone[i]) continue; // a stuck glob has left PHYS_Projectile and PHYS_Falling
        const Vec3 away = shot.location - body.move.location;
        const double distance = uworld::length(away);
        if (distance == 0 || distance >= mode.deflectRadius || uworld::dot(away, aim) / distance <= mode.deflectCone)
            continue;
        const uworld::BodyHit level = tick.world.trace(body.move.location, shot.location);
        if (level.fraction < 1 || level.startsInside) continue;
        const double side = mode.deflectPush - distance;
        const Vec3 pushed = shot.velocity + right * (uworld::dot(shot.velocity, right) > 0 ? side : -side);
        const double length = uworld::length(pushed);
        if (length > 0) shot.velocity = pushed * (uworld::length(shot.velocity) / length);
    }
}

} // namespace

bool meleeTouches(const Tick& tick, int index, const FireMode& mode) {
    const Body& body = tick.game.bodies[static_cast<std::size_t>(index)];
    const Vec3 start = startOf(body, mode);
    if (mode.rule == FireRule::Hammer) {
        // ImpactHammer.Firing: a body, never the level, this far ahead.
        const SegmentHit hit = traceSegment(tick, start, start + aimOf(body.yaw, body.pitch) * HAMMER_TOUCH, index, false);
        return hit.body >= 0;
    }
    const SegmentHit hit = traceSegment(tick, start, meleeEnd(body, mode, start), index, false);
    return hit.fraction < 1; // a trace meeting nothing reports 1
}

int lockPick(const Tick& tick, int index, const FireMode& mode) {
    const Body& body = tick.game.bodies[static_cast<std::size_t>(index)];
    const Vec3 start = startOf(body, mode);
    const Vec3 aim = aimOf(body.yaw, body.pitch);
    const Vec3 eye = eyeOf(body);
    double best = mode.lockAim;
    int pick = -1;
    for (std::size_t i = 0; i < tick.game.bodies.size(); ++i) {
        const Body& other = tick.game.bodies[i];
        if (static_cast<int>(i) == index || !other.alive()) continue;
        const Vec3 way = other.move.location - start;
        const double along = uworld::dot(aim, way);
        const double distance = uworld::length(way);
        if (along <= 0 || distance >= mode.lockRange || along / distance <= best) continue;
        // LineOfSightTo: the level hides nothing between the eye and its centre.
        const uworld::BodyHit level = tick.world.trace(eye, other.move.location);
        if (level.fraction < 1 || level.startsInside) continue;
        best = along / distance;
        pick = static_cast<int>(i);
    }
    return pick;
}

void fire(Tick& tick, int index, const FireMode& mode, double scale, bool second) {
    Body& body = tick.game.bodies[static_cast<std::size_t>(index)];
    Carried& carried = body.weapons[static_cast<std::size_t>(body.weapon)];

    const bool scalesCount = mode.charge && mode.charge->scales == ChargeScales::Count;
    const double damageScale = mode.charge && !scalesCount ? scale : 1;
    const Vec3 start = startOf(body, mode, second);
    // A charge paid at its press and its steps (Game.cpp's fireBody).
    const std::uint32_t spend = mode.charge ? 0 : mode.ammo;

    switch (mode.archetype) {
    case Archetype::InstantHit: {
        carried.ammo -= spend;
        const std::uint32_t spread = spreadOf(body, mode, second);
        for (std::uint32_t pellet = 0; pellet < mode.pellets; ++pellet) {
            const Vec3 aim = spreadAim(tick.game, body.yaw, body.pitch, spread);
            const Vec3 end = start + aim * mode.range;
            const SegmentHit hit = traceSegment(tick, start, end, index, true);
            const Vec3 stop = start + (end - start) * std::min(hit.fraction, 1.0);
            tick.game.events.push_back(Event{Event::Kind::InstantHit, start, stop, 0});
            if (hit.body >= 0) instantHit(tick, hit.body, index, start, end, hit.fraction, mode, damageScale);
            const Projectile* met =
                hit.shot < 0 ? nullptr : &tick.set.projectiles[tick.game.shots[static_cast<std::size_t>(hit.shot)].kind];
            if (met != nullptr && isTarget(*met))
                knockDisc(tick, hit.shot, mode.damage * damageScale, aim * (mode.momentum * damageScale));
            else if (met != nullptr && met->shotDownRadius > 0)
                hurtShot(tick, hit.shot, mode.damage * damageScale, stop);
            else if (met != nullptr) {
                // ShockRifle.ProcessTraceHit's UseAmmo: on top of the shot's own,
                // and nothing when too little is left; the combo goes off anyway.
                const std::uint32_t more = tick.set.combo(met->combo)->ammo;
                if (carried.ammo >= more) carried.ammo -= more;
                setOffCombo(tick, hit.shot, index);
            }
        }
        break;
    }
    case Archetype::Melee: {
        carried.ammo -= spend;
        const Vec3 aim = aimOf(body.yaw, body.pitch);
        const Vec3 end = meleeEnd(body, mode, start);
        const SegmentHit hit = traceSegment(tick, start, end, index, false);
        const Vec3 stop = start + (end - start) * std::min(hit.fraction, 1.0);
        tick.game.events.push_back(Event{Event::Kind::Melee, start, stop, 0});
        // ImpactHammer's alt: the farther the hit, the harder.
        const Body* struck = hit.body < 0 ? nullptr : &tick.game.bodies[static_cast<std::size_t>(hit.body)];
        const double inset =
            struck == nullptr ? 0 : struck->hitInset * struck->size.radius - HIT_EARLY * uworld::length(end - start);
        const double distanceFactor =
            mode.distanceScale > 0 ? (uworld::length(stop - start) + inset) / mode.distanceScale : 1;
        const double effect = damageScale * distanceFactor;
        if (hit.body >= 0) {
            const bool inReach = mode.reach == 0 || uworld::length(stop - body.move.location) <= mode.reach;
            // ChainSaw: its cut pulls along the aim (a momentum below 0), its
            // slash pushes along the firer's right-hand axis.
            const Vec3 right = axesOf(body.yaw, body.pitch).right;
            const Vec3 push = aim * mode.momentum + right * mode.momentumSide;
            if (inReach) tick.owed.push_back(Owed{hit.body, mode.damage * effect, push * effect, index});
        } else if (hit.surface && (mode.selfMomentum > 0 || mode.selfDamage > 0)) {
            // The hammer against a wall or floor hurts its firer by distance
            // and throws it back by charge too (S2), the charge counted as at
            // least 1 (ImpactHammer.ProcessTraceHit).
            const double push = mode.rule == FireRule::Hammer ? std::max(effect, 1.0) : effect;
            tick.owed.push_back(Owed{index, mode.selfDamage * distanceFactor, aim * (-mode.selfMomentum * push), index});
        }
        if (mode.deflectRadius > 0) deflect(tick, body, mode);
        break;
    }
    case Archetype::Projectile: {
        std::uint32_t count = mode.count;
        if (scalesCount)
            count = std::max<std::uint32_t>(1, static_cast<std::uint32_t>(std::floor(mode.count * scale + 1e-9)));
        if (scalesCount && mode.charge->step == 0 && mode.ammo > 0) {
            // A continuous count charge pays for the rest of its rounds now.
            count = std::min(count, 1 + carried.ammo / mode.ammo);
            carried.ammo -= mode.ammo * (count - 1);
        }
        carried.ammo -= spend;
        // UT_Eightball.FireRockets: locked on, every rocket seeks.
        const bool locked = !mode.lockProjectile.empty() && body.lockTarget >= 0;
        const std::string& name = locked ? mode.lockProjectile : mode.projectile;
        const auto kind = static_cast<std::uint32_t>(
            std::ranges::find(tick.set.projectiles, name, &Projectile::name) - tick.set.projectiles.begin());
        const std::size_t first = tick.spawned.size();
        launchAll(tick, index, mode, kind, count, start, damageScale, second);
        if (locked)
            for (std::size_t i = first; i < tick.spawned.size(); ++i) tick.spawned[i].seeking = body.lockTarget;
        break;
    }
    case Archetype::Beam: static_cast<void>(beam(tick, index, mode)); break;
    case Archetype::Throw:
    case Archetype::Teleport: break; // the Translocator's: Game.cpp's translocate (SS 4.10)
    case Archetype::Guide: {
        // SS 4.11: one shell, launched as a projectile is, steered from the aim.
        carried.ammo -= spend;
        const auto kind = static_cast<std::uint32_t>(
            std::ranges::find(tick.set.projectiles, mode.projectile, &Projectile::name) - tick.set.projectiles.begin());
        launch(tick, kind, index, start, body.yaw, body.pitch, body.move.velocity, 1, 1);
        Shot& shell = tick.spawned.back();
        shell.guided = true;
        shell.steerYaw = shell.aimYaw = body.yaw;
        shell.steerPitch = shell.aimPitch = body.pitch;
        break;
    }
    }
}

bool beam(Tick& tick, int index, const FireMode& mode) {
    Body& body = tick.game.bodies[static_cast<std::size_t>(index)];
    Carried& carried = body.weapons[static_cast<std::size_t>(body.weapon)];
    const bool begins = body.beamFor == 0;
    // INV-7: a press it cannot pay for starts nothing; a beam out of ammo stops.
    if (begins ? carried.ammo < mode.pressAmmo + mode.ammo : mode.ammo > 0 && carried.ammo == 0) return false;
    if (begins) {
        carried.ammo -= mode.pressAmmo;
        body.beamSince = BEAM_NEVER_HIT;
    }
    // PulseGun.AltFiring: `ammo` each time the hold passes `ammo-every`,
    // what is past it kept toward the next.
    body.beamAmmo += tick.dt;
    if (mode.ammo > 0 && body.beamAmmo > mode.ammoEvery) {
        body.beamAmmo -= mode.ammoEvery;
        carried.ammo -= std::min(mode.ammo, carried.ammo);
    }
    // PBolt grows a piece a tick: `extend` a second, up to its range.
    body.beamFor += tick.dt;
    const double reach = mode.extend > 0 ? std::min(mode.range, mode.extend * body.beamFor) : mode.range;
    const Vec3 start = startOf(body, mode);
    const Vec3 aim = aimOf(body.yaw, body.pitch);
    const Vec3 end = start + aim * reach;
    const SegmentHit hit = traceSegment(tick, start, end, index, false);
    tick.game.events.push_back(Event{Event::Kind::Beam, start, start + (end - start) * std::min(hit.fraction, 1.0), 0});

    // PBolt.CheckBeam. The beam stores its hold on a body and hurts it once
    // the store passes `hit-every`, so its whole-number damage is not cut to
    // nothing a tick. A body it leaves takes what was stored; one it first
    // touches takes `first-hit` of hold at once, less if it touched one
    // within twice that.
    const auto hurt = [&](int victim, double held) {
        if (held > 0) tick.owed.push_back(Owed{victim, mode.damage * held, aim * (mode.momentum * held), index});
    };
    body.beamSince += tick.dt;
    if (hit.body != body.beamVictim) {
        if (body.beamVictim >= 0) hurt(body.beamVictim, body.beamHeld);
        else hurt(hit.body, std::min(0.5 * body.beamSince, mode.firstHit));
        body.beamHeld = 0;
        body.beamVictim = hit.body;
    }
    if (hit.body < 0) return true;
    body.beamSince = 0;
    body.beamHeld += tick.dt;
    if (body.beamHeld > mode.hitEvery) {
        hurt(hit.body, body.beamHeld);
        body.beamHeld = 0;
    }
    return true;
}

} // namespace detail
} // namespace uta::ugame
