// Teleporters in one level -- Teleporters.h.

#include "uworld/Teleporters.h"

#include "core/Angles.h"
#include "core/Ascii.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <string_view>
#include <variant>

namespace uta::uworld {
namespace {

using ubundle::PropertyRecord;

/// The actor's own value of `name` (folded), else its class's default.
const PropertyRecord* resolved(std::string_view name, ubundle::ValueKind kind, const ubundle::ActorPlacement& actor,
                               const ubundle::ActorClass& actorClass) {
    for (const auto* list : {&actor.properties, &actorClass.defaults})
        for (const PropertyRecord& record : *list)
            if (record.arrayIndex == 0 && record.kind == kind && asciiFolded(record.name) == name) return &record;
    return nullptr;
}

/// A heading as a unit vector in the horizontal plane: UT's vector(Rotator)
/// with pitch 0, its yaw a whole number of units, as a Rotator's is.
Vec3 headingOf(double yaw) noexcept {
    const auto units = static_cast<std::int32_t>(std::llround(std::fmod(yaw, 65536.0)));
    return {core::cosineOf(units), core::sineOf(units), 0};
}

/// UT's FRand, in [0, 1), from the raw generator. Each standard library has
/// its own distributions, and a run must repeat on every compiler
/// (docs/design.md, Determinism); the engine is the standard's.
double unitDraw(std::minstd_rand& pick) {
    constexpr double SPAN = double(std::minstd_rand::max() - std::minstd_rand::min()) + 1;
    return double(pick() - std::minstd_rand::min()) / SPAN;
}

bool finite(const Vec3& v) noexcept { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

/// What a Teleporter class's Touch does for the player.
enum class Touches : std::uint8_t { Stock, JumpPad, Nobody };

constexpr auto among = [](const auto& names, std::string_view name) {
    return std::find(names.begin(), names.end(), name) != names.end();
};

/// UTA-0463's census of the install's subclasses (2026-11-11), by the
/// functions each defines. These replace only PlayTeleportEffect, or nothing,
/// so they send as Teleporter does. A map's own class is named by the map, so
/// those are matched by class name with Teleporter as the parent.
constexpr std::array STOCK_PATHS{std::string_view("engine.teleporter"), std::string_view("botpack.visibleteleporter"),
                                 std::string_view("unrealshare.favoritesteleporter"),
                                 std::string_view("teleporter.myteleporter"),
                                 std::string_view("sevenb.sbstealthteleporter")};
constexpr std::array EFFECTS_ONLY_NAMES{std::string_view("teleporterquestionmark"), std::string_view("teleporter_q"),
                                        std::string_view("silentteleporter"), std::string_view("extremeteleporter"),
                                        std::string_view("extendedapteleporter"), std::string_view("teleporterfix")};
/// UTA-0464, from their compiled Touch (2026-12-01): each turns away monsters
/// or bots and passes the player to Teleporter's Touch, or calls it first.
/// MyToggleTeleporter replaces only PostBeginPlay and Trigger. Every map's
/// copy of each reads the same, or defines nothing.
constexpr std::array PLAYER_PASSES_NAMES{std::string_view("playerteleporter"), std::string_view("myteleporter"),
                                         std::string_view("noscriptedpawnteleporter"),
                                         std::string_view("randomteleporter"), std::string_view("mytoggleteleporter")};
/// RacistTeleporter sends only what IsA its ToTeleportClass; these are the
/// names the player is: PlayerPawn and its parents.
constexpr std::string_view RACIST_NAME = "racistteleporter";
constexpr std::array PLAYER_IS{std::string_view("playerpawn"), std::string_view("pawn"), std::string_view("actor"),
                               std::string_view("object")};
/// swJumpPad, and BCEJumpPad: the same source with bBotsOnly added.
constexpr std::array JUMP_PAD_NAMES{std::string_view("swjumppad"), std::string_view("bcejumppad")};
/// YawTeleporter's Accept passes Teleporter's no Source, so bChangesYaw faces
/// the body the destination's own way.
constexpr std::string_view OWN_YAW_NAME = "yawteleporter";
/// UTA-0527: a map's PlayerDest that defines Accept turns the arriving player
/// to face its own way after Teleporter's Accept. Some maps' copy defines no
/// functions at all, and so is a stock Teleporter.
constexpr std::string_view FACES_OWN_WAY_NAME = "playerdest";

/// A map subclass's own name, folded; empty for any other class.
std::string_view mapSubclassName(const ubundle::ActorClass& actorClass) {
    if (actorClass.ancestry.empty() || actorClass.ancestry.front() != "engine.teleporter") return {};
    const std::string_view path = actorClass.path;
    return path.substr(path.rfind('.') + 1); // npos + 1 is 0: the whole path
}

/// The rest, BotTeleporter, SaveMonsters and ScriptedPawnTeleporter among them,
/// turn the player away or have a Touch this cannot read.
Touches touchesOf(const ubundle::ActorClass& actorClass, std::string_view toTeleportClass) {
    if (among(STOCK_PATHS, actorClass.path)) return Touches::Stock;
    const std::string_view name = mapSubclassName(actorClass);
    // YawTeleporter keeps Teleporter's Touch.
    if (among(EFFECTS_ONLY_NAMES, name) || among(PLAYER_PASSES_NAMES, name) || name == OWN_YAW_NAME)
        return Touches::Stock;
    if (name == RACIST_NAME) return among(PLAYER_IS, toTeleportClass) ? Touches::Stock : Touches::Nobody;
    if (among(JUMP_PAD_NAMES, name)) return Touches::JumpPad;
    return Touches::Nobody;
}

/// An actor's fields, its own value else its class's default; an absent
/// field is UnrealScript's zero.
struct Fields {
    const ubundle::ActorPlacement& actor;
    const ubundle::ActorClass& actorClass;

    [[nodiscard]] Vec3 vector(std::string_view name) const {
        const PropertyRecord* record = resolved(name, ubundle::ValueKind::Vector, actor, actorClass);
        if (record == nullptr) return {};
        const auto& v = std::get<std::array<float, 3>>(record->value);
        return {v[0], v[1], v[2]};
    }
    [[nodiscard]] double number(std::string_view name) const {
        const PropertyRecord* record = resolved(name, ubundle::ValueKind::Float, actor, actorClass);
        return record == nullptr ? 0.0 : double(std::get<float>(record->value));
    }
    [[nodiscard]] std::uint8_t byte(std::string_view name) const {
        const PropertyRecord* record = resolved(name, ubundle::ValueKind::Byte, actor, actorClass);
        return record == nullptr ? 0 : std::get<std::uint8_t>(record->value);
    }
    [[nodiscard]] std::string text(std::string_view name, ubundle::ValueKind kind) const {
        const PropertyRecord* record = resolved(name, kind, actor, actorClass);
        return record == nullptr ? std::string() : asciiFolded(std::get<std::string>(record->value));
    }
    [[nodiscard]] bool flag(std::string_view name) const {
        const PropertyRecord* record = resolved(name, ubundle::ValueKind::Bool, actor, actorClass);
        return record != nullptr && std::get<bool>(record->value);
    }
};

/// The class's own default of a float: UnrealScript's `default.` reads it,
/// whatever the actor sets.
double classDefault(std::string_view name, const ubundle::ActorClass& actorClass) {
    for (const PropertyRecord& record : actorClass.defaults)
        if (record.arrayIndex == 0 && record.kind == ubundle::ValueKind::Float && asciiFolded(record.name) == name)
            return std::get<float>(record.value);
    return 0;
}

JumpPad jumpPadOf(const Fields& fields) {
    JumpPad pad;
    pad.angle = fields.number("jumpangle");
    pad.angleRand = fields.number("anglerand");
    pad.angleMode = fields.byte("anglerandmode");
    pad.minAngle = fields.number("minangle");
    pad.maxAngle = fields.number("maxangle");
    pad.minAngleCurve = fields.number("minanglecurve");
    pad.minAngleFinder = fields.number("minanglefinder");
    pad.targetZOffset = fields.number("targetzoffset");
    pad.targetRand = fields.vector("targetrand");
    pad.traceGround = fields.flag("btraceground");
    pad.teamOnly = fields.flag("bteamonly");
    pad.botsOnly = fields.flag("bbotsonly");
    pad.teamNumber = fields.byte("teamnumber");
    pad.wait = classDefault("jumpwait", fields.actorClass);
    return pad;
}

bool finite(const JumpPad& pad) noexcept {
    return std::isfinite(pad.angle) && std::isfinite(pad.angleRand) && std::isfinite(pad.minAngle)
           && std::isfinite(pad.maxAngle) && std::isfinite(pad.minAngleCurve) && std::isfinite(pad.minAngleFinder)
           && std::isfinite(pad.targetZOffset) && finite(pad.targetRand) && std::isfinite(pad.wait);
}

/// UT's Teleporter.Touch tells a URL naming another level by a / or a #.
bool namesAnotherLevel(std::string_view url) noexcept {
    return url.find('/') != std::string_view::npos || url.find('#') != std::string_view::npos;
}

} // namespace

Teleporters Teleporters::fromPlacements(const ubundle::Placements& placements) {
    using ubundle::ValueKind;
    std::vector<Teleporter> list;
    std::vector<std::size_t> padActors; ///< for each jump pad in `list`, in order, its actor's index
    for (std::size_t a = 0; a < placements.actors.size(); ++a) {
        const ubundle::ActorPlacement& actor = placements.actors[a];
        if (actor.classIndex >= placements.classes.size()) continue;
        const ubundle::ActorClass& actorClass = placements.classes[actor.classIndex];
        if (!ubundle::isOrDescendsFrom(actorClass, "engine.teleporter")) continue;
        const Fields fields{actor, actorClass};
        const Touches touches = touchesOf(actorClass, fields.text("toteleportclass", ValueKind::Name));

        Teleporter teleporter;
        teleporter.location = fields.vector("location");
        if (const PropertyRecord* rotation = resolved("rotation", ValueKind::Rotator, actor, actorClass))
            teleporter.yaw = std::get<std::array<std::int32_t, 3>>(rotation->value)[1];
        teleporter.tag = fields.text("tag", ValueKind::Name);
        teleporter.url = fields.text("url", ValueKind::String);
        teleporter.enabled = fields.flag("benabled");
        // PostBeginPlay: an empty URL is a destination only, with no collision.
        // A jump pad skips that, but with no URL its PostTouch finds nothing.
        teleporter.sends = touches != Touches::Nobody && fields.flag("bcollideactors") && !teleporter.url.empty();
        teleporter.ownYaw = mapSubclassName(actorClass) == OWN_YAW_NAME;
        teleporter.facesOwnWay =
            mapSubclassName(actorClass) == FACES_OWN_WAY_NAME && among(actorClass.functions, "accept");
        teleporter.radius = fields.number("collisionradius");
        teleporter.halfHeight = fields.number("collisionheight");
        teleporter.changesYaw = fields.flag("bchangesyaw");
        teleporter.changesVelocity = fields.flag("bchangesvelocity");
        teleporter.reversesX = fields.flag("breversesx");
        teleporter.reversesY = fields.flag("breversesy");
        teleporter.reversesZ = fields.flag("breversesz");
        teleporter.targetVelocity = fields.vector("targetvelocity");
        if (touches == Touches::JumpPad) teleporter.jumpPad = jumpPadOf(fields);
        // A crafted map's NaN would teleport a body to nowhere.
        if (!finite(teleporter.location) || !finite(teleporter.targetVelocity) || !std::isfinite(teleporter.radius)
            || !std::isfinite(teleporter.halfHeight))
            continue;
        if (teleporter.jumpPad && !finite(*teleporter.jumpPad)) continue; // UTA-0718
        if (teleporter.jumpPad) padActors.push_back(a);
        list.push_back(std::move(teleporter));
    }

    // Each jump pad's target: the last actor, of any class, whose Tag its URL
    // names, as PostTouch's AllActors loop leaves JumpTarget.
    std::size_t next = 0;
    for (Teleporter& teleporter : list) {
        if (!teleporter.jumpPad) continue;
        const std::size_t self = padActors[next++];
        if (teleporter.url.empty()) continue;
        for (std::size_t a = 0; a < placements.actors.size(); ++a) {
            const ubundle::ActorPlacement& actor = placements.actors[a];
            if (a == self || actor.classIndex >= placements.classes.size()) continue;
            const Fields fields{actor, placements.classes[actor.classIndex]};
            if (fields.text("tag", ValueKind::Name) != teleporter.url) continue;
            const Vec3 at = fields.vector("location");
            const double height = fields.number("collisionheight");
            if (!finite(at) || !std::isfinite(height)) continue;
            teleporter.jumpPad->target = at;
            teleporter.jumpPad->targetHeight = height;
        }
    }
    return Teleporters(std::move(list));
}

Teleporters::Teleporters(std::vector<Teleporter> list)
    : list_(std::move(list)), touching_(list_.size(), false), extremeSwitch_(list_.size(), false),
      launchedAt_(list_.size(), -std::numeric_limits<double>::infinity()) {}

namespace {

/// UT's cylinder touch: the two cylinders overlap on both axes.
bool overlaps(const Teleporter& teleporter, const BodySize& size, const Vec3& at) noexcept {
    if (!teleporter.sends) return false;
    const double dx = at.x - teleporter.location.x, dy = at.y - teleporter.location.y;
    const double reach = teleporter.radius + size.radius;
    return std::abs(at.z - teleporter.location.z) < teleporter.halfHeight + size.halfHeight
           && dx * dx + dy * dy < reach * reach;
}

} // namespace

void Teleporters::markTouching(const BodySize& size, const Vec3& at) {
    for (std::size_t i = 0; i < list_.size(); ++i) touching_[i] = overlaps(list_[i], size, at);
}

std::optional<Arrival> Teleporters::touch(const BodyWorld& world, const BodySize& size, const Vec3& location,
                                          const Vec3& velocity, double yaw, const MoveRules& rules, double dt) {
    now_ += dt;
    std::optional<Arrival> arrival;
    for (std::size_t i = 0; i < list_.size() && !arrival; ++i) {
        const Teleporter& source = list_[i];
        if (touching_[i] || !overlaps(source, size, location)) continue;
        if (!source.enabled) continue;
        if (source.jumpPad) {
            arrival = launch(i, world, size, location, rules);
            if (arrival) arrival->yaw = yaw;
            continue;
        }
        if (namesAnotherLevel(source.url)) continue;

        std::vector<std::size_t> destinations;
        for (std::size_t j = 0; j < list_.size(); ++j)
            if (j != i && list_[j].tag == source.url) destinations.push_back(j);
        if (destinations.empty()) continue;
        const Teleporter& dest =
            list_[destinations[pick_() % destinations.size()]];
        // A jump pad's Accept refuses every arrival.
        if (dest.jumpPad || !world.fits(size, dest.location)) continue;

        // Teleporter.Accept, for a pawn.
        Arrival landed{dest.location, velocity, yaw};
        if (dest.changesYaw) {
            const double turned = dest.ownYaw ? double(dest.yaw) : double(dest.yaw) + 32768 + yaw - double(source.yaw);
            landed.yaw = std::fmod(turned, 65536.0);
            if (landed.yaw < 0) landed.yaw += 65536;
        }
        if (dest.changesVelocity) {
            landed.velocity = dest.targetVelocity;
        } else {
            if (dest.changesYaw) {
                const Vec3 oldDir = headingOf(yaw);
                const double along = dot(velocity, oldDir);
                landed.velocity = velocity - oldDir * along + headingOf(landed.yaw) * along;
            }
            if (dest.reversesX) landed.velocity.x = -landed.velocity.x;
            if (dest.reversesY) landed.velocity.y = -landed.velocity.y;
            if (dest.reversesZ) landed.velocity.z = -landed.velocity.z;
        }
        if (dest.facesOwnWay) landed.yaw = std::fmod(std::fmod(double(dest.yaw), 65536.0) + 65536.0, 65536.0);
        arrival = landed;
    }
    markTouching(size, arrival ? arrival->location : location);
    return arrival;
}

namespace {

// swJumpPad's own constants, as its source spells them.
constexpr double DEGREE_TO_UROT = 182.04444444;
constexpr double UROT_TO_DEGREE = 0.00549316;
/// The player's team: PlayerReplicationInfo's "255 = None for player".
constexpr std::uint8_t PLAYER_TEAM = 255;

/// UnrealScript's FClamp.
double clampTo(double v, double low, double high) noexcept { return v < low ? low : (v > high ? high : v); }

/// `base` to the power `exponent`, for `base` above 0, from +, *, / and
/// exact scalings alone: std::pow is the platform's (docs/design.md,
/// Determinism). ln base comes from its mantissa's atanh series, and e^z
/// from 2^n times a Taylor series for what is left, within ln 2 / 2 of 0.
double powerOf(double base, double exponent) noexcept {
    constexpr double LN2 = std::numbers::ln2;
    int e = 0;
    double m = std::frexp(base, &e); // base = m 2^e exactly, m in [1/2, 1)
    if (m < std::numbers::sqrt2 / 2) {
        m *= 2;
        --e;
    }
    const double t = (m - 1) / (m + 1); // |t| < 0.18: ln m = 2 atanh t
    const double t2 = t * t;
    double series = 0;
    for (int k = 21; k >= 1; k -= 2) series = series * t2 + 1.0 / k;
    const double z = exponent * (2 * t * series + e * LN2);
    if (!(z > -1200)) return 0; // and a NaN
    if (z > 1200) return std::numeric_limits<double>::infinity();
    const double n = std::round(z / LN2);
    const double r = z - n * LN2;
    double grown = 1;
    for (int k = 16; k >= 1; --k) grown = 1 + grown * r / k;
    return std::ldexp(grown, static_cast<int>(n));
}

/// UnrealScript's VRand: a point drawn in the cube until it falls in the
/// unit ball, as a direction. Its draws come x, y, z, in that order.
Vec3 randomUnit(std::minstd_rand& pick) {
    for (;;) {
        const double x = 2 * unitDraw(pick) - 1;
        const double y = 2 * unitDraw(pick) - 1;
        const double z = 2 * unitDraw(pick) - 1;
        const Vec3 v{x, y, z};
        const double squared = dot(v, v);
        if (squared <= 1 && squared > 1e-18) return v * (1 / std::sqrt(squared));
    }
}

/// TraceGround: the floor straight below `from`, found by a body too small to
/// matter, as UT's zero-extent Trace finds it. None where there is no floor
/// within 32768.
std::optional<Vec3> groundBelow(const BodyWorld& world, const Vec3& from) {
    constexpr BodySize POINT{0.5, 0.5};
    const Vec3 to{from.x, from.y, from.z - 32768};
    const BodyHit hit = world.sweep(POINT, from, to);
    if (hit.fraction >= 1) return std::nullopt;
    const Vec3 centre = from + (to - from) * hit.fraction;
    return Vec3{centre.x, centre.y, centre.z - POINT.halfHeight};
}

} // namespace

std::optional<Arrival> Teleporters::launch(std::size_t pad, const BodyWorld& world, const BodySize& size,
                                           const Vec3& location, const MoveRules& rules) {
    const JumpPad& jump = *list_[pad].jumpPad;
    // PostTouch, in its order: a target, then BCEJumpPad's bots and the team.
    if (!jump.target || jump.botsOnly) return std::nullopt;
    if (jump.teamOnly && PLAYER_TEAM != jump.teamNumber) return std::nullopt;
    // Not again for the same body within the class's JumpWait.
    if (!(now_ - launchedAt_[pad] > jump.wait)) return std::nullopt;
    launchedAt_[pad] = now_;

    // CalcVelocity, from the feet to the target's.
    const Vec3 origin{location.x, location.y, location.z - size.halfHeight};
    const Vec3 below{jump.target->x, jump.target->y, jump.target->z - jump.targetHeight};
    Vec3 targetAt = below;
    if (jump.traceGround) targetAt = groundBelow(world, *jump.target).value_or(below);
    if (jump.targetRand.x != 0 || jump.targetRand.y != 0 || jump.targetRand.z != 0) {
        const Vec3 r = randomUnit(pick_);
        targetAt = targetAt + Vec3{r.x * jump.targetRand.x, r.y * jump.targetRand.y, r.z * jump.targetRand.z};
    }
    targetAt.z += jump.targetZOffset;

    const Vec3 delta = targetAt - origin;
    const double distance = std::sqrt(delta.x * delta.x + delta.y * delta.y);
    const std::int32_t pitchToTarget = core::angleOf(distance, delta.z);
    const std::int32_t yawToTarget = core::angleOf(delta.x, delta.y);
    const double gravity = -rules.gravity.z;

    // GetAngle.
    double wanted = 0;
    switch (jump.angleMode) {
    case 0: // AM_Random
        wanted = jump.angleRand == 0
                     ? jump.angle
                     : jump.angle + jump.angleRand * unitDraw(pick_);
        break;
    case 1: // AM_Extremes: JumpAngle + AngleRand first, then each in turn
        extremeSwitch_[pad] = !extremeSwitch_[pad];
        wanted = jump.angle + (extremeSwitch_[pad] ? jump.angleRand : 0);
        break;
    case 2: // AM_Owned: the other teams take the steeper angle
        wanted = jump.angle + (PLAYER_TEAM != jump.teamNumber ? jump.angleRand : 0);
        break;
    default: break; // GetAngle falls off its switch: 0
    }
    double angle = clampTo(wanted, jump.minAngle, jump.maxAngle);
    // Steeper than the line to the target, or the arc cannot reach it.
    const double least =
        clampTo(double(static_cast<std::int32_t>(pitchToTarget * UROT_TO_DEGREE)) + 1, jump.minAngle, jump.maxAngle);
    if (least > angle) {
        const double alpha = 1 - powerOf(1 - least / jump.maxAngle, jump.minAngleCurve);
        angle = clampTo(least + (jump.maxAngle - least) * jump.minAngleFinder * alpha, jump.minAngle, jump.maxAngle);
    }

    // The rotator's pitch, whole units: the speed is for the arc it launches on.
    // UTA-0718: an angle no turn holds launches nothing; the cast below needs it.
    if (!(std::abs(angle) <= 360)) return std::nullopt;
    const auto pitch = static_cast<std::int32_t>(angle * DEGREE_TO_UROT);
    const double tangent = core::sineOf(pitch) / core::cosineOf(pitch);
    double speed = distance * std::sqrt(gravity * (tangent * tangent + 1) / (2 * (distance * tangent - delta.z)));
    if (speed == 0) speed = rules.jumpZ;
    // UT would launch a NaN velocity where the arc has no solution; this
    // launches nothing.
    if (!std::isfinite(speed)) return std::nullopt;
    Arrival launched;
    launched.location = location;
    const double level = core::cosineOf(pitch);
    launched.velocity =
        Vec3{level * core::cosineOf(yawToTarget), level * core::sineOf(yawToTarget), core::sineOf(pitch)} * speed;
    launched.launched = true;
    return launched;
}

} // namespace uta::uworld
