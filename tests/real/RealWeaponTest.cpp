// UTA-0019's real-asset case, INV-6 of docs/specs/UTA-0019-weapon-set.md:
// replaying every weapon run SS 4.7 recorded on DM-Deck16][, the stock set
// matches the original.
//
// The recordings are read from the directory UTA_WEAPON_RECORDINGS names,
// one ut-record run, through readMovementRecording; with no such directory
// the case fails, never skips. Every run in summary.tsv is replayed, each row
// under its own dt; a run summary.tsv marks missed is checked for damage,
// momentum and flight, never timing (SS 4.7).
//
// TWO BODIES: 0 is the firer, 1 the target. EACH ROW STARTS BOTH FROM THE
// RECORDING'S STATE -- position, velocity, physics -- as RealMovementTest's
// rows do. The weapon's own state (refire, charge, ammo) and the shots carry
// on from our ticks: they are what is under test.
//
// ROWS AND TICKS. Our tick k runs row k's keys over row k's dt, and its
// result is row k's W and P lines: the recorder writes a row after the
// tick's press has fired (UTARecPawn.PlayerInput calls Fire before LogTick)
// and before the tick's actors move. A D line carries the row it lands
// before, so a hit after row k's log reads k + 1: within INV-6's tick. So
// does a shot or a spend the weapon's own tick makes, after the row: a row
// past the first is read as either frame (ticksFrom), and a shot's flight is
// compared age for age with ours.
//
// A ROW IS LOGGED AFTER ITS TICK'S HITS. A body a D line at tick k hit
// starts tick k from that line's place, velocity and physics from before
// the hit, not from row k's, which already carry the push. A target ours
// has yet to hit, a tick late, starts the next ticks from them too. A
// launch a tick late reaches a body over other ticks than the original's,
// so its hits are compared as one on each side.
// THE WEAPON'S OWN TRACE HURTS THE TARGET BEFORE THAT FRAME MOVES IT, ours
// after: a target hit so while falling is judged without the gravity our
// tick gave it. Shots, and hits on the firer, come after the move in both.
//
// THE ORIGINAL HOVERS, OURS DOES NOT (UTA-0017 SS 3 item 4). Each body's
// height above our floor at row 0 is taken off its recorded heights, and the
// firer's off its shots', so a shot meets a body as the recorded one did.
// THE LEVEL STANDS WHERE THE ORIGINAL'S DOES, so a shot that low meets a
// floor early. A kind that bounces and has no blast is raised by the firer's
// hover from the tick of its first bounce, and flown at the recorded height
// from then on. One with a blast is judged against the bodies and stays low:
// its bounces are taken from the recording and not compared; a bounce that
// would leave it under the floor raises it too, from that tick. A kind that
// sticks is raised the same way from the tick ours first sticks, so it lands
// where the recorded one did; stuck to a floor it is as near the bodies.
//
// THE EYE IS THE RECORDING'S. The original's view shakes with each shot
// (PlayerPawn.ShakeView), which moves where the next one starts; a server's
// eye, and ours, stays put. Each tick's firer takes the recorded eye height.
//
// THE LEVEL ONLY, NO MOVERS: the runs stand on open floor.
//
// A TELEPORT (UTA-0466) is logged in its press's row, so the row a
// Translocator's alt fire teleports in is where ours must land; a telefrag
// is a death with no D line, compared by the tick the target's health goes.

#include "ugame/Game.h"
#include "ugame/WeaponSet.h"
#include "uworld/BodyCollision.h"
#include "uworld/Movement.h"

#include "RealLevel.h"
#include "support/MovementRecording.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace ugame = uta::ugame;
namespace uworld = uta::uworld;
using uworld::Vec3;

/// INV-6's tolerances: ticks, units, units a second.
constexpr std::int64_t MAX_TICK_ERROR = 1;
constexpr double MAX_POSITION_ERROR = 1;
constexpr double MAX_VELOCITY_ERROR = 1;

// INV-6's allowed differences (user, 2026-11-13 and 2026-11-15).
/// A blast at the firer's own feet. The original's player hovers 4.8 over
/// the floor and ours stands on it, so the blast is that much nearer our
/// centre: the recorded push is 3.30 up for 1 across, ours 2.92.
constexpr std::array<std::string_view, 2> HOVER_RUNS{"rocket-floor", "rocket-jump"};
constexpr double HOVER_DAMAGE_ERROR = 3;
constexpr double HOVER_VELOCITY_ERROR = 25;
/// UTA-0465 (user, 2026-11-23): in a run where a Redeemer's wave may hit,
/// each hit's damage is within this; a push on a body that landed or was
/// pressed against a wall in that frame is not compared, as the original
/// hovers and keeps a falling body's speed into a wall (UTA-0506); and a
/// run at a missed rate may count one hit more or fewer.
constexpr double WAVE_DAMAGE_ERROR = 12;
/// A wave's push is its damage plus 20, so the damage allowance, 8 before
/// hardcore's 1.5, is as many units a second of push.
constexpr double WAVE_VELOCITY_ERROR = 8;
/// How far past a frame's move a hit body is swept along its speed across
/// to find a wall it is pressed against.
constexpr double WALL_PROBE = 2;
/// Our cadence does not move with the frame rate (user, 2026-11-13; every
/// held weapon, user 2026-11-15). The original sleeps whole ticks between
/// shots and carries nothing over; ours carries each refire's overshoot.
/// Its chainsaw cuts 22 to 24 ticks apart at 85 frames a second where ours
/// cuts every 24, and over a hold its Minigun and Pulse Gun drift up to
/// three ticks from ours: a run of a mode that sleeps may fire one shot
/// more or fewer, and its shots land within three ticks.
constexpr std::int64_t STEADY_TICK_ERROR = 3;
/// A body moved onto a shot keeps the push here (user, 2026-11-15). The
/// original logs the push and then drops it, its falling move overwriting
/// the velocity: the logged one has the frame's gravity from part way
/// through that move, so a tick's gravity is allowed on such a hit.
/// Where a stuck shot rests: recorded ones lie up to 2.5 along their path
/// from ours, either way, and 0.9 apart on one flat floor.
constexpr double MAX_REST_ERROR = 3;

constexpr int FIRER = 0, TARGET = 1;

/// UTA-0466: a recorded player moving further than this between rows teleported.
constexpr double TELEPORT_JUMP = 60;

/// Below this speed a bounce is not compared: the shot is settling, several
/// bounces to a tick, and does no damage (UTChunk.ProcessTouch).
constexpr double SETTLING = 200;

/// Below this speed a projectile alive at row 0 is the level's, not the run's.
constexpr double STILL = 50;

/// The most times a tick a split kind breaks in is drawn again, for as many
/// pieces hitting at once as the original's.
constexpr std::uint64_t PIECE_REDRAWS = 4096;

struct Run {
    std::string name, rate;
    bool timed = false; ///< summary.tsv's ok: the run held its rate
};

/// Every summary.tsv row.
std::vector<Run> runsOf(const fs::path& directory) {
    std::ifstream summary(directory / "summary.tsv");
    REQUIRE(summary.good());
    std::vector<Run> runs;
    std::string line;
    std::getline(summary, line); // the header
    while (std::getline(summary, line)) {
        std::istringstream cells(line);
        std::vector<std::string> cell;
        for (std::string c; std::getline(cells, c, '\t');) cell.push_back(c);
        REQUIRE(cell.size() >= 3);
        runs.push_back({cell[0], cell[1], cell.back() == "ok"});
    }
    return runs;
}

Vec3 vec(const std::array<double, 3>& a) { return {a[0], a[1], a[2]}; }

uworld::Physics physicsOf(const std::string& recorded) {
    return recorded == "PHYS_Falling" ? uworld::Physics::Falling : uworld::Physics::Walking;
}

std::string folded(std::string text) {
    std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

/// The set's weapon standing for `className` (`Botpack.UT_Eightball`), or -1.
int weaponOf(const ugame::WeaponSet& set, const std::string& className) {
    for (std::size_t i = 0; i < set.weapons.size(); ++i)
        if (set.weapons[i].className == folded(className)) return static_cast<int>(i);
    return -1;
}

/// The set's projectile a recorded class stands for; empty for one that is
/// not a shot (a shell case, a tracer, a beam's piece).
std::string kindOf(const std::string& cls) {
    static const std::map<std::string, std::string, std::less<>> KINDS{
        {"RocketMk2", "rocket"},     {"UT_Grenade", "grenade"},     {"UTChunk1", "flak-chunk"},
        {"UTChunk2", "flak-chunk"},  {"UTChunk3", "flak-chunk"},    {"UTChunk4", "flak-chunk"},
        {"flakslug", "flak-shell"},  {"UT_BioGel", "bio-gel"},      {"BioGlob", "bio-glob"},
        {"ShockProj", "shock-ball"}, {"PlasmaSphere", "plasma"},    {"Razor2", "razor"},
        {"Razor2Alt", "razor-alt"},  {"UT_SeekingRocket", "seeking-rocket"},
        {"TranslocatorTarget", "translocator-disc"},  {"WarShell", "redeemer-shell"},
        {"GuidedWarshell", "guided-shell"}};
    const auto found = KINDS.find(cls);
    return found == KINDS.end() ? std::string{} : found->second;
}

/// How far above our floor the original stands at `at`.
double hoverAt(const uworld::BodyWorld& world, const uworld::BodySize& size, const Vec3& at) {
    const Vec3 drop{0, 0, -50};
    const uworld::BodyHit floor = world.sweep(size, at, at + drop);
    REQUIRE(floor.fraction < 1);
    return -drop.z * floor.fraction;
}

/// One recorded shot: its rows, by row; each is logged before that frame moves it.
struct RecordedShot {
    std::string kind;
    std::int64_t first = 0;
    std::vector<std::pair<std::int64_t, uta::test::RecordedProjectile>> rows;
};

/// One of our shots, followed from tick to tick.
struct OurShot {
    std::uint32_t kind = 0;
    std::int64_t first = 0;
    std::map<std::int64_t, ugame::Shot> rows; ///< k + 1: after our tick k; its first, the launch
    int recorded = -1;                        ///< the recorded shot it was matched to
    std::int64_t late = 0;                    ///< rows the recorded one's launch is after ours
    std::uint32_t bounces = 0;                ///< as of our last tick
    bool raised = false;                      ///< flown at the recorded height; its rows are kept lowered
};

/// A hit as both sides see it: damage summed over a tick, and the victim's
/// velocity after it.
struct Hit {
    std::int64_t tick = 0;
    int victim = 0;
    double damage = 0;
    Vec3 velocity{};
    bool traced = false; ///< ours: by the weapon's own trace, not a shot
    /// What a split's pieces pushed. Ours sets `burst` in a tick a split
    /// kind breaks: its pieces' cones are drawn, and the ones that hit in
    /// that tick are never logged, so the replay cannot copy their draws.
    Vec3 pieces{};
    bool burst = false;
    /// Theirs: a body that moved onto the shot, whose push the original dropped.
    bool lost = false;
    /// Theirs: a body that landed, or was pressed against a wall, in the
    /// frame it was hit (UTA-0465: the original hovers, and keeps a falling
    /// body's speed into a wall; ours does neither).
    bool unsettled = false;
};

/// The worst of each comparison over a run.
struct Errors {
    std::size_t ourShots = 0, theirShots = 0, ourHits = 0, theirHits = 0, ourSpends = 0, theirSpends = 0;
    std::int64_t shotTick = 0, hitTick = 0, spendTick = 0;
    double damage = 0, velocity = 0, spawn = 0, flight = 0, bounce = 0;
    double rest = 0; ///< a stuck shot's, apart from its flight
    std::string damageAt, velocityAt, spawnAt, flightAt, bounceAt, restAt;
    std::size_t unmatched = 0;
    bool randomHits = false;    ///< the mode draws its hits: counts are not compared
    bool waves = false;         ///< UTA-0465: a Redeemer's shell flies, so a wave may hit
    bool steady = false;        ///< the mode's original sleeps between shots
    // UTA-0466: telefrags, by tick, and where each teleport landed.
    std::size_t ourGibs = 0, theirGibs = 0, ourTeleports = 0, theirTeleports = 0;
    std::int64_t gibTick = 0;
    double teleport = 0;
    std::string teleportAt;
    std::size_t outOfRange = 0; ///< recorded draws outside our rule's range
    std::string outOfRangeAt;
};

/// The angle between two directions, in UT99's units (65536 a turn).
double angleUnits(const Vec3& a, const Vec3& b) {
    const double c = uworld::dot(a, b) / (uworld::length(a) * uworld::length(b));
    return std::acos(std::clamp(c, -1.0, 1.0)) * 65536 / (2 * 3.14159265358979323846);
}

/// What a launch may draw at random (SS 3 item 6): the kind's own speed and
/// turn, and, for several shots from one press under a rule, Fire.cpp's
/// UT_Eightball draws -- a rocket after the first x 0.9 to 1.1, a grenade
/// turned up to 750 in pitch, yaw and roll, each started up to 4 back.
struct LaunchRange {
    double speed = 0, turn = 0, back = 0;
    [[nodiscard]] bool random() const { return speed > 0 || turn > 0 || back > 0; }
};

LaunchRange rangeOf(const ugame::FireMode& mode, const ugame::Projectile& kind, bool several) {
    LaunchRange range{kind.speedRandom, 2 * std::numbers::sqrt2 * kind.turnRandom, 0};
    if (several && mode.rule == ugame::FireRule::RocketFan) {
        range.back = 4;
        range.speed += 0.1 * kind.speed;
    }
    if (several && mode.rule == ugame::FireRule::GrenadeCluster) {
        range.back = 4;
        range.turn += 2 * std::sqrt(3.0) * 750;
    }
    return range;
}

/// Whether a recorded launch velocity lies in `range`, against `ours`, our
/// own launch of it: its speed about the kind's, and its direction within
/// both launches' turns, less their lift. A cluster's draw turns the whole
/// velocity, lift and all (UT_Eightball's grenades), which keeps its
/// length: the speed is solved from that length about an aim rising
/// `aimUp`, once `gained`, what a tick flown before the row added, is
/// taken off.
bool launchInRange(const ugame::Projectile& kind, const LaunchRange& range, Vec3 recorded, Vec3 ours, double aimUp,
                   const Vec3& gained) {
    // |aim * along + lift up| is the launch's length, for `along` the speed.
    const double size = uworld::length(recorded - gained);
    const double lift = kind.lift;
    const double along = -lift * aimUp + std::sqrt(std::max(0.0, size * size - lift * lift * (1 - aimUp * aimUp)));
    recorded.z -= lift;
    ours.z -= lift;
    constexpr double SPEED_SLACK = 1, TURN_SLACK = 20;
    const bool speed = std::abs(along - kind.speed) <= range.speed + SPEED_SLACK;
    const bool turn = angleUnits(recorded, ours) <= range.turn + TURN_SLACK;
    return speed && turn;
}

/// How far our tick is from a recorded row. A row past the first shows what
/// the press did in its own frame, or what the weapon's tick did in the
/// frame before, after that frame's row: the recording cannot say which.
std::int64_t ticksFrom(std::int64_t ours, std::int64_t row) {
    const std::int64_t same = std::abs(ours - row);
    return row > 0 ? std::min(same, std::abs(ours - (row - 1))) : same;
}

/// The worst distance between our sorted ticks and the recorded rows, of one length.
std::int64_t worstTick(const std::vector<std::int64_t>& ours, const std::vector<std::int64_t>& rows) {
    std::int64_t worst = 0;
    for (std::size_t i = 0; i < std::min(ours.size(), rows.size()); ++i)
        worst = std::max(worst, ticksFrom(ours[i], rows[i]));
    return worst;
}

/// UTA_WEAPON_RUN names a run whose every hit, shot and spend is printed.
bool detailed(const uta::test::MovementRecording& recording) {
    const char* run = std::getenv("UTA_WEAPON_RUN");
    return run != nullptr && recording.run == run;
}

std::string str(const Vec3& v) {
    std::ostringstream out;
    out << "(" << v.x << " " << v.y << " " << v.z << ")";
    return out.str();
}

/// THE ORIGINAL'S SLEEP ENDS AT THE TICK NEAREST ITS TIME, and carries
/// nothing over: a mode that sleeps between shots keeps a cadence of whole
/// ticks, which moves with the frame rate. Ours keeps its times at any rate
/// (INV-5). So a run is replayed with each such mode's times rounded to that
/// run's ticks, at least one, and a hair under, so a row a hair longer or
/// shorter than `dt` does not move a shot by a tick. The sleepers: both
/// Minigun modes, the Enforcer's alt, the Pulse Gun's primary and the
/// Chainsaw's, which sleeps 0.15 twice a cut and once, and a tick, after
/// the press's.
/// Whether the original's mode sleeps between shots (see `slept`).
bool sleeps(const ugame::Weapon& weapon, bool alt) {
    if (alt) return weapon.alt && (weapon.name == "minigun" || weapon.name == "enforcer");
    // The Enforcer's primary: 0.404 s at 30 frames a second, 0.391 at 85
    // (user, 2026-11-22, UTA-0468's double runs).
    return weapon.name == "minigun" || weapon.name == "pulse-gun" || weapon.name == "chainsaw" ||
           weapon.name == "enforcer";
}

ugame::WeaponSet slept(ugame::WeaponSet set, double dt) {
    const auto ticks = [dt](double time) { return std::max(1.0, std::round(time / dt)); };
    const auto whole = [&](double& time) {
        if (time > 0) time = (ticks(time) - 0.002) * dt;
    };
    const auto sleeper = [&whole](ugame::FireMode& fire) {
        whole(fire.windUp);
        whole(fire.refire);
        whole(fire.refireLead);
        whole(fire.spinRefire);
    };
    // PBolt grows a piece a tick, whatever the tick: here `extend` is its
    // 81 over this run's.
    const auto grown = [dt](ugame::FireMode& fire) {
        if (fire.extend > 0) fire.extend = 81 / dt;
    };
    for (ugame::Weapon& weapon : set.weapons) {
        grown(weapon.primary);
        if (weapon.alt) grown(*weapon.alt);
        if (weapon.name != "chainsaw" && sleeps(weapon, false)) sleeper(weapon.primary);
        if (sleeps(weapon, true)) sleeper(*weapon.alt);
        if (weapon.name == "chainsaw") {
            const double sleep = ticks(0.15);
            weapon.primary.refire = (2 * sleep - 0.002) * dt;
            weapon.primary.refireLead = (1 - sleep) * dt;
        }
    }
    return set;
}

/// `timed`: the run held its rate. One that did not is never judged on
/// timing (SS 4.7), so its shots are paired by order of launch, not by tick.
Errors replay(const uworld::BodyWorld& world, const ugame::WeaponSet& stock,
              const uta::test::MovementRecording& recording, bool timed) {
    const bool detail = detailed(recording);
    const auto& rows = recording.ticks;
    std::vector<double> dts;
    for (const auto& row : rows) dts.push_back(row.dt);
    std::ranges::nth_element(dts, dts.begin() + static_cast<std::ptrdiff_t>(dts.size() / 2));
    const ugame::WeaponSet set = slept(stock, dts[dts.size() / 2]);
    REQUIRE(recording.weapon.size() == rows.size());
    // A run with no target logs no G lines; its target is dead and away.
    const bool targeted = !recording.target.empty();
    REQUIRE((!targeted || recording.target.size() == rows.size()));

    const uworld::BodySize size{recording.pawn.at("CollisionRadius"), recording.pawn.at("CollisionHeight")};
    const uworld::MoveRules rules;
    const int inHand = weaponOf(set, recording.begin.at("weapon"));
    REQUIRE(inHand >= 0);
    const auto switchTo = recording.begin.find("switch");
    const int other = switchTo == recording.begin.end() || switchTo->second.empty()
                          ? -1
                          : weaponOf(set, switchTo->second);

    // The mode under test: alt where the run ever holds alt fire, of the
    // weapon the run ends with, whose shots the run is for (UTA-0499): the
    // one N raises, or, pressed twice, the first again (UTA-0502).
    int presses = 0;
    for (std::size_t k = 0; k < rows.size(); ++k)
        if (rows[k].keys.find('N') != std::string::npos && (k == 0 || rows[k - 1].keys.find('N') == std::string::npos))
            ++presses;
    const int endsWith = other >= 0 && presses % 2 == 1 ? other : inHand;
    const ugame::Weapon& weapon = set.weapons[static_cast<std::size_t>(endsWith)];
    const bool alt = std::ranges::any_of(rows, [](const auto& row) { return row.keys.find('A') != std::string::npos; });
    const ugame::FireMode* mode = alt && weapon.alt ? &*weapon.alt : &weapon.primary;

    // The bodies, each carrying only the run's weapons.
    ugame::Game game;
    for (int i = 0; i < 2; ++i) {
        ugame::Body body;
        body.size = size;
        body.weapons.resize(set.weapons.size());
        body.health = 1e9;
        game.bodies.push_back(body);
    }
    ugame::Body& firer = game.bodies[FIRER];
    firer.hitInset = ugame::PLAYER_HIT_INSET; // UTARecPawn is a PlayerPawn; the target a Pawn (UTA-0498)
    // The recorder gives full ammo (UTARec.GiveWeapon); row 0 is after its
    // first press.
    firer.weapons[static_cast<std::size_t>(inHand)] =
        ugame::Carried{true, set.weapons[static_cast<std::size_t>(inHand)].ammoMax};
    if (other >= 0)
        firer.weapons[static_cast<std::size_t>(other)] =
            ugame::Carried{true, set.weapons[static_cast<std::size_t>(other)].ammoMax};
    firer.weapon = inHand;
    const double firerHover = hoverAt(world, size, vec(rows[0].location));
    const double targetHover = targeted ? hoverAt(world, size, vec(recording.target[0].location)) : 0;
    if (!targeted) game.bodies[TARGET].health = 0;

    // The kinds this run's weapons launch, and what those split into.
    std::set<std::string> launched;
    for (const int carried : {inHand, other}) {
        if (carried < 0) continue;
        const ugame::Weapon& gun = set.weapons[static_cast<std::size_t>(carried)];
        for (const ugame::FireMode* fire : {&gun.primary, gun.alt ? &*gun.alt : nullptr}) {
            if (fire == nullptr || fire->projectile.empty()) continue;
            launched.insert(fire->projectile);
            if (!fire->lockProjectile.empty()) launched.insert(fire->lockProjectile); // UTA-0468
            const ugame::Projectile* kind = set.projectile(fire->projectile);
            if (kind != nullptr && !kind->splitInto.empty()) launched.insert(kind->splitInto);
        }
    }

    // UTA-0468: a run's incoming shot, launched by the target on tick 0
    // (UTARec.LaunchIncoming), flies in ours from its first recorded row.
    const auto incoming = recording.begin.find("incoming");
    std::string incomingKind;
    if (incoming != recording.begin.end() && !incoming->second.empty()) {
        incomingKind = kindOf(incoming->second.substr(incoming->second.find('.') + 1));
        REQUIRE(!incomingKind.empty());
        launched.insert(incomingKind);
    }
    // UTA-0468: a run that picked up a second copy carries it doubled.
    if (const auto give = recording.begin.find("give"); give != recording.begin.end() && !give->second.empty()) {
        REQUIRE(weaponOf(set, give->second) == inHand);
        firer.weapons[static_cast<std::size_t>(inHand)].doubled = true;
    }

    // The recorded shots. One alive at row 0 and all but still is the level's
    // own, left by an earlier run; so is one of a kind this run's weapons
    // do not launch (an earlier run's grenade, still in the air).
    std::map<std::string, RecordedShot> theirs;
    std::vector<std::string> theirOrder;
    std::vector<std::string> before;
    for (const auto& p : recording.projectiles) {
        if (p.tick == 0 && uworld::length(vec(p.velocity)) < STILL) before.push_back(p.name);
        if (std::ranges::find(before, p.name) != before.end()) continue;
        const std::string kind = kindOf(p.cls);
        if (kind.empty() || !launched.contains(kind)) continue;
        auto [at, fresh] = theirs.try_emplace(p.name, RecordedShot{kind, p.tick, {}});
        if (fresh) theirOrder.push_back(p.name);
        at->second.rows.emplace_back(p.tick, p);
    }

    // The recorded hits, summed per tick and victim, and the spends.
    // A piece's push is its kind's momentum, undiminished: a line of that
    // size is a piece's.
    std::vector<double> pieceMomenta;
    for (const std::string& name : launched)
        if (const ugame::Projectile* kind = set.projectile(name); kind != nullptr && !kind->splitInto.empty())
            if (const ugame::Projectile* piece = set.projectile(kind->splitInto); piece != nullptr)
                pieceMomenta.push_back(piece->momentum);
    // Of the pieces split kinds launched in a tick, how many hit at once:
    // those launched, less those of their kinds still flying after it. -1
    // where nothing split.
    const auto piecesHit = [&set](const ugame::Game& before, const ugame::Game& after) {
        const auto count = [](const ugame::Game& game, std::uint32_t kind) {
            return static_cast<int>(std::ranges::count(game.shots, kind, &ugame::Shot::kind));
        };
        int launched = 0, flying = 0;
        bool split = false;
        for (std::uint32_t k = 0; k < set.projectiles.size(); ++k) {
            const ugame::Projectile& kind = set.projectiles[k];
            const int gone = count(before, k) - count(after, k);
            if (kind.splitInto.empty() || gone <= 0) continue;
            const auto into = static_cast<std::uint32_t>(
                std::ranges::find(set.projectiles, kind.splitInto, &ugame::Projectile::name) - set.projectiles.begin());
            split = true;
            launched += gone * static_cast<int>(kind.splitCount);
            flying += count(after, into) - count(before, into);
        }
        return split ? launched - flying : -1;
    };
    std::vector<Hit> theirHits;
    std::map<std::int64_t, int> theirPieceHits; // per tick, the pieces' hits
    for (const auto& d : recording.damage) {
        const int victim = d.victim.starts_with("UTARecTarget") ? TARGET : FIRER;
        if (theirHits.empty() || theirHits.back().tick != d.tick || theirHits.back().victim != victim)
            theirHits.push_back({d.tick, victim, 0, {}});
        Hit& hit = theirHits.back();
        hit.damage += d.health0 - d.health1;
        hit.velocity = vec(d.velocity1);
        // UTA-0465: landed in this frame, or pressed against a wall: a sweep
        // from where it was hit, along its speed across, a frame's move and
        // WALL_PROBE more, meets the level.
        if (d.tick > 0) {
            const auto row = static_cast<std::size_t>(d.tick - 1);
            const std::string& was = victim == FIRER ? rows[std::min(row, rows.size() - 1)].physics
                                     : targeted        ? recording.target[std::min(row, recording.target.size() - 1)].physics
                                                       : d.physics0;
            const bool landed = was == "PHYS_Falling" && d.physics0 == "PHYS_Walking";
            const Vec3 across{d.velocity0[0], d.velocity0[1], 0};
            const double speed = uworld::length(across);
            const Vec3 at = vec(d.location) - Vec3{0, 0, victim == FIRER ? firerHover : targetHover};
            const uworld::BodyHit wall =
                speed > 1 ? world.sweep(size, at, at + across * ((speed * rows[std::min(row, rows.size() - 1)].dt + WALL_PROBE) / speed))
                          : uworld::BodyHit{};
            hit.unsettled = hit.unsettled || landed || (speed > 1 && (wall.startsInside || wall.fraction < 1));
        }
        const double m = uworld::length(vec(d.momentum));
        if (std::ranges::any_of(pieceMomenta, [m](double p) { return std::abs(m - p) <= 1; })) {
            hit.pieces = hit.pieces + (vec(d.velocity1) - vec(d.velocity0));
            ++theirPieceHits[d.tick];
        }
        // A falling body whose next row keeps its speed across, a push
        // across logged: it moved onto the shot, and the push was dropped.
        if (victim == TARGET && targeted && d.physics0 == "PHYS_Falling" &&
            static_cast<std::size_t>(d.tick) < recording.target.size()) {
            const auto across = [](const std::array<double, 3>& v) { return Vec3{v[0], v[1], 0}; };
            const Vec3 kept = across(recording.target[static_cast<std::size_t>(d.tick)].velocity);
            if (uworld::length(kept - across(d.velocity0)) < 1 && uworld::length(across(d.velocity1) - across(d.velocity0)) > 1)
                hit.lost = true;
        }
    }
    std::vector<std::int64_t> theirSpends;
    if (recording.weapon[0].ammo >= 0 && recording.weapon[0].ammo < set.weapons[static_cast<std::size_t>(inHand)].ammoMax)
        theirSpends.push_back(0);
    for (std::size_t k = 1; k < recording.weapon.size(); ++k) {
        const auto& was = recording.weapon[k - 1];
        const auto& now = recording.weapon[k];
        if (was.weapon == now.weapon && now.ammo < was.ammo) theirSpends.push_back(static_cast<std::int64_t>(k));
    }

    Errors e;
    e.steady = sleeps(weapon, alt) || (other >= 0 && sleeps(set.weapons[static_cast<std::size_t>(other)], alt));
    const auto outOfRange = [&e](const std::string& at) {
        if (e.outOfRange++ == 0) e.outOfRangeAt = at;
    };
    std::vector<bool> claimed(theirOrder.size(), false);

    if (!incomingKind.empty()) {
        const auto first = std::ranges::find_if(recording.projectiles, [&incomingKind](const auto& p) {
            return p.tick == 0 && kindOf(p.cls) == incomingKind;
        });
        REQUIRE(first != recording.projectiles.end());
        const auto kind = static_cast<std::uint32_t>(
            std::ranges::find(set.projectiles, incomingKind, &ugame::Projectile::name) - set.projectiles.begin());
        const ugame::Projectile& projectile = set.projectiles[kind];
        Vec3 at = vec(first->location);
        at.z -= firerHover;
        const Vec3 v = vec(first->velocity);
        game.shots.push_back(ugame::Shot{.kind = kind, .owner = TARGET, .location = at, .velocity = v, .previous = at,
                                         .acceleration = v * (projectile.acceleration / uworld::length(v)),
                                         .lifetime = projectile.lifetime});
    }

    // Our replay.
    std::vector<OurShot> ours;
    std::vector<int> live; // per game.shots, an index into `ours`
    std::vector<Hit> ourHits;
    std::vector<std::int64_t> ourSpends;
    std::vector<std::int64_t> ourGibTicks; // UTA-0466: telefrags
    bool switchWasHeld = false;
    for (std::size_t k = 0; k + 1 < rows.size(); ++k) {
        const auto& row = rows[k];
        const auto& w = recording.weapon[k];

        auto place = [](ugame::Body& body, Vec3 at, const std::array<double, 3>& v, const std::string& physics,
                        double hover) {
            at.z -= hover;
            body.move.location = at;
            body.move.velocity = vec(v);
            body.move.physics = physicsOf(physics);
        };
        // The first hit at this tick on each body holds its state before.
        std::array<const uta::test::RecordedDamage*, 2> firstHit{};
        for (const auto& d : recording.damage)
            if (d.tick == static_cast<std::int64_t>(k)) {
                auto& slot = firstHit[d.victim.starts_with("UTARecTarget") ? TARGET : FIRER];
                if (slot == nullptr) slot = &d;
            }
        const auto* firerHit = firstHit[FIRER];
        bool afterPhysics = false; // the target is placed as a D line found it: a shot's is after that frame's physics
        place(game.bodies[FIRER], vec(firerHit ? firerHit->location : row.location),
              firerHit ? firerHit->velocity0 : row.velocity,
              firerHit ? firerHit->physics0 : row.physics, firerHover);
        if (targeted) {
            const auto& g = recording.target[k];
            // A recorded hit ours has yet to land (a refire a tick late)
            // holds the target as it was before the hit, for as many ticks
            // as ours may be late: a steady cadence's three (INV-6). The
            // oldest such hit holds it, even where a later one is logged at
            // this tick: that one's state already carries a push ours owes.
            const auto* hit = firstHit[TARGET];
            const std::int64_t hold = e.steady ? STEADY_TICK_ERROR : MAX_TICK_ERROR;
            for (std::int64_t back = 1; back <= hold && back <= static_cast<std::int64_t>(k); ++back) {
                const auto last = static_cast<std::int64_t>(k) - back;
                const auto late = std::ranges::find_if(recording.damage, [last](const auto& d) {
                    return d.tick == last && d.victim.starts_with("UTARecTarget");
                });
                const bool landed = std::ranges::any_of(
                    ourHits, [last](const Hit& h) { return h.victim == TARGET && h.tick >= last - 1; });
                if (late == recording.damage.end()) continue;
                if (landed) break;
                hit = &*late;
            }
            // A shot's hit is logged a row after the tick ours lands in. Once
            // ours has landed as many ticks of shots' hits as are logged by
            // this row, its D line is spent: the target is as its own row
            // has it, hit and yet to move.
            const auto now = static_cast<std::int64_t>(k);
            std::set<std::int64_t> logged, landed;
            for (const auto& d : recording.damage)
                if (d.tick <= now && d.victim.starts_with("UTARecTarget")) logged.insert(d.tick);
            for (const Hit& h : ourHits)
                if (h.victim == TARGET && !h.traced) landed.insert(h.tick);
            if (hit != nullptr && hit->tick == now && landed.size() >= logged.size()) hit = nullptr;
            afterPhysics = hit != nullptr;
            place(game.bodies[TARGET], vec(hit ? hit->location : g.location), hit ? hit->velocity0 : g.velocity,
                  hit ? hit->physics0 : g.physics, targetHover);
        }

        // The original's view shakes as it fires, and a shot starts from
        // the shaken eye; ours holds still, as a server's does. A press
        // fires before its frame moves the eye, at this row's height; the
        // weapon's own tick fires after, at the next row's.
        const ugame::Body& hand = game.bodies[FIRER];
        // A refire takes the height the original's same shot -- the one its
        // spend count pairs it with -- was fired at: the row its spend is
        // logged at, where ours runs within the tick error of it (UTA-0499).
        const bool atRest = hand.refireLeft <= 0 && hand.winding < 0 && hand.charging < 0;
        std::size_t eyeRow = atRest ? k : k + 1;
        if (!atRest && ourSpends.size() < theirSpends.size()) {
            const std::int64_t theirSpend = theirSpends[ourSpends.size()];
            const std::int64_t near = e.steady ? STEADY_TICK_ERROR : MAX_TICK_ERROR;
            if (std::abs(theirSpend - static_cast<std::int64_t>(k)) <= near)
                eyeRow = static_cast<std::size_t>(theirSpend);
        }
        game.bodies[FIRER].eyeHeight = recording.weapon[eyeRow].eyeHeight;

        std::array<uworld::MoveCommand, 2> commands{};
        auto& c = commands[FIRER];
        c.forward = row.forward / 6000;
        c.strafe = row.strafe / 6000;
        c.yaw = w.yaw;
        c.pitch = w.pitch;
        c.jump = row.keys.find('J') != std::string::npos;
        c.duck = row.keys.find('D') != std::string::npos;
        c.fire = row.keys.find('P') != std::string::npos;
        c.altFire = row.keys.find('A') != std::string::npos;
        // N raises the carried weapon; pressed again, the first (UTARec.SwitchNow).
        const bool switchHeld = other >= 0 && row.keys.find('N') != std::string::npos;
        if (switchHeld && !switchWasHeld) {
            const ugame::Body& b = game.bodies[FIRER];
            const int to = b.next >= 0 ? b.next : b.pending >= 0 ? b.pending : b.weapon;
            c.weaponPick = static_cast<std::int8_t>(to == other ? inHand : other);
        }
        switchWasHeld = switchHeld;
        commands[TARGET].yaw = 0;

        const std::vector<ugame::Carried> carriedBefore = game.bodies[FIRER].weapons;
        const std::array<double, 2> healthBefore{game.bodies[0].health, game.bodies[1].health};
        // A raised shot flies at the recorded height, the bodies below theirs
        // by their hover. One whose lifetime ends this tick blasts from where
        // it is, so it is lowered into the bodies' frame first.
        for (std::size_t i = 0; i < game.shots.size(); ++i) {
            ugame::Shot& shot = game.shots[i];
            if (set.projectiles[shot.kind].expireExplodes && !shot.stuck &&
                ours[static_cast<std::size_t>(live[i])].raised && shot.age + row.dt >= shot.lifetime)
                shot.location.z -= firerHover;
        }
        ugame::Game gameBefore = game;
        const std::vector<ugame::Shot>& shotsBefore = gameBefore.shots;

        ugame::tick(world, set, rules, game, commands, row.dt);
        const auto tick = static_cast<std::int64_t>(k);
        // UTA-0466: a teleport. The original's moves the player in the
        // press's input, so row k logs where it landed. Our disc may fly low
        // by the firer's hover or at the recorded height, so the nearer is taken.
        const auto firersDisc = [&set](const ugame::Shot& shot) {
            return shot.owner == FIRER && set.projectiles[shot.kind].strike == ugame::Strike::Settle;
        };
        if (commands[FIRER].altFire && std::ranges::any_of(gameBefore.shots, firersDisc) &&
            std::ranges::none_of(game.shots, firersDisc) && game.bodies[FIRER].move.physics == uworld::Physics::Falling) {
            ++e.ourTeleports;
            const Vec3 logged = vec(row.location);
            const Vec3 got = game.bodies[FIRER].move.location;
            const double d = std::min(uworld::length(got - logged),
                                      uworld::length(got - (logged - Vec3{0, 0, firerHover})));
            if (d > e.teleport) e.teleport = d, e.teleportAt = "tick " + std::to_string(tick);
        }
        // A split's pieces that hit in the tick it breaks are never logged,
        // so their drawn cones cannot be copied. The tick is drawn again from
        // other states of the one generator until as many pieces hit as the
        // original's did, logged in this row or the next.
        if (piecesHit(gameBefore, game) >= 0) {
            const auto logged = [&](std::int64_t t) {
                const auto at = theirPieceHits.find(t);
                return at == theirPieceHits.end() ? 0 : at->second;
            };
            const int want = logged(tick) + logged(tick + 1);
            for (std::uint64_t n = 1; piecesHit(gameBefore, game) != want && n <= PIECE_REDRAWS; ++n) {
                ugame::Game trial = gameBefore;
                trial.random = gameBefore.random + n * 0x9E3779B97F4A7C15u;
                const std::uint64_t state = trial.random;
                ugame::tick(world, set, rules, trial, commands, row.dt);
                if (piecesHit(gameBefore, trial) != want) continue;
                gameBefore.random = state;
                game = std::move(trial);
            }
        }
        if (detail)
            for (const ugame::Event& event : game.events)
                if (event.kind == ugame::Event::Kind::Explosion || event.kind == ugame::Event::Kind::Combo)
                    std::cout << "  explosion " << tick << " at " << str(event.from) << " radius " << event.radius << "\n";
                else if (event.kind == ugame::Event::Kind::Melee)
                    std::cout << "  melee " << tick << " from " << str(event.from) << " to " << str(event.to) << "\n";

        // A weapon may fire in the tick it comes up: any weapon's ammo counts.
        for (std::size_t i = 0; i < carriedBefore.size(); ++i)
            if (game.bodies[FIRER].weapons[i].ammo < carriedBefore[i].ammo) {
                ourSpends.push_back(tick);
                break;
            }
        for (int b = 0; b < 2; ++b) {
            const double lost = healthBefore[static_cast<std::size_t>(b)] - game.bodies[static_cast<std::size_t>(b)].health;
            if (lost <= 0) {
                // UTA-0465: a wave's act far out pushes and does no damage, which
                // the original logs as a D line of 0. The tick again with no
                // waves tells whether one pushed this body.
                if (gameBefore.waves.empty()) continue;
                ugame::Game calm = gameBefore;
                calm.waves.clear();
                ugame::tick(world, set, rules, calm, commands, row.dt);
                if (uworld::length(calm.bodies[static_cast<std::size_t>(b)].move.velocity -
                                   game.bodies[static_cast<std::size_t>(b)].move.velocity) < 1e-9)
                    continue;
            }
            // A telefrag is a death, not damage: the original logs no D line
            // for it (Pawn.gibbedBy), so it is compared by tick below.
            if (game.bodies[static_cast<std::size_t>(b)].health <= ugame::GIBBED_HEALTH) {
                ourGibTicks.push_back(tick);
                continue;
            }
            // The weapon's own trace hurts the target before that frame
            // moves it (the weapon ticks first), ours after: a target falling
            // through the tick has gained its gravity. A shot ticks after
            // both bodies, and a firer before its weapon, as ours do; but a
            // target placed as a shot found it has fallen that tick already.
            const auto at = static_cast<std::size_t>(b);
            Vec3 velocity = game.bodies[at].move.velocity;
            const bool traced = std::ranges::any_of(game.events, [](const ugame::Event& event) {
                return event.kind == ugame::Event::Kind::Melee || event.kind == ugame::Event::Kind::InstantHit ||
                       event.kind == ugame::Event::Kind::Beam;
            });
            if (b == TARGET && (traced || afterPhysics) && gameBefore.bodies[at].move.physics == uworld::Physics::Falling &&
                game.bodies[at].move.physics == uworld::Physics::Falling)
                velocity.z -= rules.gravity.z * row.dt;
            Hit hit{tick, b, lost, velocity, traced};
            // A split kind broke: the tick again with its pieces pushing
            // nothing, which draws as this one did, gives their push.
            for (const ugame::Shot& old : shotsBefore) {
                const ugame::Projectile& kind = set.projectiles[old.kind];
                if (kind.splitInto.empty() || std::ranges::count(game.shots, old.kind, &ugame::Shot::kind) >=
                                                  std::ranges::count(shotsBefore, old.kind, &ugame::Shot::kind))
                    continue;
                ugame::WeaponSet still = set;
                for (ugame::Projectile& p : still.projectiles)
                    if (p.name == kind.splitInto) p.momentum = 0;
                ugame::Game again = gameBefore;
                ugame::tick(world, still, rules, again, commands, row.dt);
                hit.pieces = game.bodies[at].move.velocity - again.bodies[at].move.velocity;
                hit.burst = true;
                break;
            }
            ourHits.push_back(hit);
        }

        // Follow our shots: survivors keep their order, the new ones come
        // last, having flown this one tick.
        // The survivors keep their order. Where some are gone, a survivor
        // is, of the shots it could be, the one that would have carried on
        // nearest to it: shots of one kind and launch are alike but for that.
        // Where it would have carried on is that shot flown the tick alone,
        // bounces and all: a chunk turned back off a wall passes near one
        // lying still, where a straight line would put it in the wall.
        std::vector<int> next;
        std::vector<std::size_t> was; // per game.shots, its index before; a new one's is unused
        std::size_t from = 0;
        std::size_t gone = shotsBefore.size();
        for (const ugame::Shot& shot : game.shots)
            if (shot.age != row.dt || shot.stuck) --gone;
        std::vector<std::optional<ugame::Shot>> carriedOn(shotsBefore.size());
        if (gone > 0)
            for (std::size_t j = 0; j < shotsBefore.size(); ++j) {
                ugame::Game alone = gameBefore;
                alone.shots = {shotsBefore[j]};
                for (ugame::Body& body : alone.bodies) body.weapon = -1;
                ugame::tick(world, set, rules, alone, std::array<uworld::MoveCommand, 2>{}, row.dt);
                if (alone.shots.size() == 1) carriedOn[j] = alone.shots[0];
            }
        for (ugame::Shot& shot : game.shots) {
            const bool fresh = shot.age == row.dt && !shot.stuck;
            int id = -1;
            if (!fresh) {
                std::size_t nearest = shotsBefore.size();
                double least = 0;
                for (std::size_t j = from; j < shotsBefore.size() && j <= from + gone; ++j) {
                    const ugame::Shot& candidate = shotsBefore[j];
                    if (candidate.kind != shot.kind || candidate.lifetime != shot.lifetime || candidate.damageScale != shot.damageScale)
                        continue;
                    const double off =
                        carriedOn[j] ? uworld::length(carriedOn[j]->location - shot.location) +
                                           uworld::length(carriedOn[j]->velocity - shot.velocity) * row.dt
                                     : uworld::length(candidate.location + candidate.velocity * row.dt - shot.location);
                    if (nearest == shotsBefore.size() || off < least) nearest = j, least = off;
                }
                REQUIRE(nearest < shotsBefore.size());
                gone -= nearest - from;
                from = nearest + 1;
                id = live[nearest];
            } else {
                id = static_cast<int>(ours.size());
                ours.push_back(OurShot{shot.kind, tick, {}, -1});
            }
            next.push_back(id);
            was.push_back(fresh ? 0 : from - 1);
        }
        live = std::move(next);

        // The recording logs a shot before it moves in a frame, so its row
        // k + 1 is ours after tick k, and its first row is the launch. Ours
        // has flown once since its launch, which is backed out of it here.
        const auto launchOf = [&](const ugame::Shot& shot) {
            const ugame::Projectile& kind = set.projectiles[shot.kind];
            ugame::Shot was = shot;
            const Vec3 moving = shot.velocity - Vec3{0, 0, rules.gravity.z * kind.gravityAfter} * row.dt;
            was.location = shot.location - moving * row.dt;
            was.velocity = moving - (Vec3{0, 0, rules.gravity.z * kind.gravity} + shot.acceleration) * row.dt;
            return was;
        };
        // Each new shot of ours to the first unclaimed recorded one of its
        // kind starting within a tick: both launch in the same order. A
        // random launch (SS 3 item 6) in its range takes the recorded first
        // move, so its flight can be compared.
        std::map<std::uint32_t, int> freshOfKind;
        for (std::size_t i = 0; i < game.shots.size(); ++i)
            if (ours[static_cast<std::size_t>(live[i])].first == tick) ++freshOfKind[game.shots[i].kind];
        for (std::size_t i = 0; i < game.shots.size(); ++i) {
            OurShot& s = ours[static_cast<std::size_t>(live[i])];
            ugame::Shot& shot = game.shots[i];
            if (s.first == tick && s.recorded < 0) {
                ugame::Shot launch = launchOf(shot);
                const ugame::Projectile& kind = set.projectiles[shot.kind];
                int best = -1;
                for (std::size_t r = 0; r < theirOrder.size(); ++r) {
                    const RecordedShot& t = theirs.at(theirOrder[r]);
                    if (claimed[r] || t.kind != kind.name ||
                        (timed && ticksFrom(tick, t.first) > (e.steady ? STEADY_TICK_ERROR : MAX_TICK_ERROR)))
                        continue;
                    best = static_cast<int>(r);
                    break;
                }
                if (best >= 0) {
                    claimed[static_cast<std::size_t>(best)] = true;
                    s.recorded = best;
                    const RecordedShot& t = theirs.at(theirOrder[static_cast<std::size_t>(best)]);
                    const auto& first = t.rows.front().second;
                    const LaunchRange range = rangeOf(*mode, kind, freshOfKind[shot.kind] > 1);
                    // A drawn fuse (SS 3 item 6) takes the recorded one: ours
                    // ends in the tick of the recorded shot's last row. One
                    // gone sooner than the fuse allows met something first,
                    // and one that outlives the run shows none: both keep ours.
                    const std::int64_t end = t.rows.back().first;
                    if (kind.lifetimeRandom > 0 && end > tick && end + 1 < static_cast<std::int64_t>(rows.size())) {
                        double alive = 0;
                        for (std::int64_t k2 = tick; k2 < end; ++k2) alive += rows[static_cast<std::size_t>(k2)].dt;
                        const double fuse = alive + 0.5 * rows[static_cast<std::size_t>(end)].dt;
                        const double slack = rows[static_cast<std::size_t>(end)].dt;
                        if (fuse > kind.lifetime + kind.lifetimeRandom + slack)
                            outOfRange(theirOrder[static_cast<std::size_t>(best)] + " fuse");
                        else if (fuse >= kind.lifetime - kind.lifetimeRandom - slack)
                            shot.lifetime = fuse;
                    }
                    if (range.random()) {
                        const std::string at = theirOrder[static_cast<std::size_t>(best)] + " launch";
                        // A shot first logged a row late has flown once (below):
                        // its velocity is judged against ours of that age.
                        Vec3 logged = vec(first.location);
                        logged.z -= firerHover;
                        const bool flown =
                            uworld::length(logged - shot.location) < uworld::length(logged - launch.location);
                        // A tick's gravity, and its acceleration along the flight.
                        const Vec3 recorded = vec(first.velocity);
                        const double recordedSpeed = uworld::length(recorded);
                        const Vec3 gained =
                            flown ? Vec3{0, 0, rules.gravity.z * (kind.gravity + kind.gravityAfter) * row.dt} +
                                        (recordedSpeed > 0 ? recorded * (kind.acceleration * row.dt / recordedSpeed)
                                                           : Vec3{})
                                  : Vec3{};
                        if (!launchInRange(kind, range, recorded, (flown ? shot : launch).velocity,
                                           ugame::aimOf(w.yaw, w.pitch).z, gained))
                            outOfRange(at);
                        // A start drawn behind ours takes the recorded one. One
                        // that has flown may also be off by what its launch drew,
                        // flown a tick.
                        if (range.back > 0 && t.first == tick + (flown ? 1 : 0)) {
                            Vec3& start = flown ? shot.location : launch.location;
                            const double turn = range.turn * 2 * std::numbers::pi / 65536;
                            const double drawn = flown ? (range.speed + kind.speed * turn) * row.dt : 0;
                            if (uworld::length(start - logged) > range.back + drawn + MAX_POSITION_ERROR) {
                                outOfRange(at);
                                if (detail)
                                    std::cout << "  " << at << ": starts " << str(start) << " | " << str(logged) << "\n";
                            }
                            start = logged;
                        }
                        // Its row of our shot's age: the next, or the one
                        // as many rows on as its launch is after ours.
                        const std::int64_t aged = t.first + (flown ? 0 : 1);
                        const auto moved = std::ranges::find(t.rows, aged, [](const auto& r) { return r.first; });
                        if (moved != t.rows.end()) {
                            Vec3 want = vec(moved->second.location);
                            want.z -= firerHover;
                            shot.location = want;
                            shot.velocity = vec(moved->second.velocity);
                        }
                    }
                }
                s.rows[tick] = launch;
                s.rows[tick + 1] = shot;
                // Only a shot the press itself fires is logged at its launch.
                // One the weapon's own tick fires -- a refire, a released
                // charge, a split -- comes after that frame's row, and is
                // first logged a row later, having flown once: nearer our
                // first flown row than our launch.
                if (best >= 0) {
                    const RecordedShot& t = theirs.at(theirOrder[static_cast<std::size_t>(best)]);
                    Vec3 logged = vec(t.rows.front().second.location);
                    logged.z -= firerHover;
                    const bool flown = uworld::length(logged - shot.location) < uworld::length(logged - launch.location);
                    s.late = t.first - (flown ? 1 : 0) - tick;
                }
                // A launch a tick from the original's makes its first move
                // over the original's frame, as its later moves do (below).
                // A random launch has taken the recorded move instead.
                if (s.late != 0 && !rangeOf(*mode, kind, freshOfKind[shot.kind] > 1).random()) {
                    const auto aged =
                        std::clamp<std::int64_t>(tick + s.late, 0, static_cast<std::int64_t>(rows.size()) - 1);
                    ugame::Game alone = gameBefore;
                    ugame::Shot start = launch;
                    start.age = 0;
                    alone.shots = {start};
                    for (ugame::Body& body : alone.bodies) body.weapon = -1;
                    ugame::tick(world, set, rules, alone, std::array<uworld::MoveCommand, 2>{},
                                rows[static_cast<std::size_t>(aged)].dt);
                    if (alone.shots.size() == 1) shot = alone.shots[0], s.rows[tick + 1] = shot;
                }
            } else if (s.recorded >= 0) {
                const std::string& name = theirOrder[static_cast<std::size_t>(s.recorded)];
                const RecordedShot& t = theirs.at(name);
                const ugame::Projectile& kind = set.projectiles[shot.kind];
                const auto rowAt = [&t](std::int64_t at) {
                    return std::ranges::find(t.rows, at, [](const auto& r) { return r.first; });
                };
                const auto prior = rowAt(tick + s.late), after = rowAt(tick + 1 + s.late);
                ugame::Shot start = gameBefore.shots[was[i]];
                // The tick again with this shot alone, keeping `off` of its
                // speed off a surface, over the recorded shot's tick of this
                // age: a launch a tick from ours flew each move over another
                // row's time.
                const auto aged = std::clamp<std::int64_t>(tick + s.late, 0, static_cast<std::int64_t>(rows.size()) - 1);
                const double flownFor = rows[static_cast<std::size_t>(aged)].dt;
                const auto with = [&](double off) {
                    ugame::WeaponSet probe = set;
                    probe.projectiles[shot.kind].bounceOff = off;
                    probe.projectiles[shot.kind].bounceOffRandom = 0;
                    ugame::Game alone = gameBefore;
                    alone.shots = {start};
                    for (ugame::Body& body : alone.bodies) body.weapon = -1;
                    ugame::tick(world, probe, rules, alone, std::array<uworld::MoveCommand, 2>{}, flownFor);
                    return alone.shots;
                };
                if (s.late != 0 && !start.stuck) {
                    const auto own = with(kind.bounceOff);
                    if (own.size() == 1) shot = own[0];
                }
                // Its first bounce, ours or the recorded one's: a kind that
                // flies straight till then turns at nothing else.
                const bool turned = prior != t.rows.end() && after != t.rows.end() && kind.gravity == 0 &&
                                    uworld::length(vec(after->second.velocity) - vec(prior->second.velocity)) > 0.01;
                const bool lands = kind.strike == ugame::Strike::Stick && shot.stuck && !start.stuck;
                // A disc (UTA-0466) bounces as a bouncing kind does until it settles.
                const bool bounces = kind.strike == ugame::Strike::Bounce || kind.strike == ugame::Strike::Settle;
                const bool raise = !s.raised && (lands || (bounces &&
                                                           kind.splashRadius == 0 && (shot.bounces > s.bounces || turned)));
                if (raise) {
                    s.raised = true;
                    start.location.z += firerHover;
                }
                const auto all = raise || shot.bounces > s.bounces ? with(1) : std::vector<ugame::Shot>{};
                if (raise && all.size() == 1 && all[0].bounces == start.bounces) {
                    // Raised, it has yet to bounce; or it sticks from the
                    // recorded height, this tick or a later one.
                    shot = all[0];
                } else if (after != t.rows.end() && (raise || shot.bounces > s.bounces)) {
                    // A bounce draws how much speed it keeps off the surface
                    // (SS 3 item 6), so ours is flown again with the recorded
                    // draw. Keeping all its speed off the surface and then
                    // half gives what the draw scales; the recorded velocity
                    // then gives the draw. That draw is held to our rule's
                    // range, the tick flown with it to the recorded row, and
                    // the flight goes on from that row. Not compared: a
                    // settling shot's bounce, a tick the recorded shot
                    // bounced in more than once, each bounce with a draw of
                    // its own, and a bounce of a shot not raised.
                    Vec3 at = vec(after->second.location);
                    if (!s.raised) at.z -= firerHover;
                    // A shot kept low is under the floor the recorded one
                    // bounced off; left there, it would start its next tick
                    // in solid and strike at once. It is flown at the
                    // recorded height from here on, as a raised kind is.
                    // This bounce was ours while low, so it is not compared.
                    const bool buried = !s.raised && world.trace(at, at).startsInside;
                    if (buried) {
                        s.raised = true;
                        at.z += firerHover;
                    }
                    const Vec3 velocity = vec(after->second.velocity);
                    const std::string where = name + " bounce at tick " + std::to_string(tick);
                    const auto half = with(0.5);
                    const auto alongOf = [](const Vec3& v, const Vec3& off) {
                        const double size = uworld::dot(off, off);
                        return uworld::length(size > 0 ? v - off * (uworld::dot(v, off) / size) : v);
                    };
                    const bool both = all.size() == 1 && half.size() == 1;
                    const Vec3 scaled = both ? (all[0].velocity - half[0].velocity) * 2 : Vec3{};
                    const double scaledSquared = uworld::dot(scaled, scaled);
                    // Once each: ours flown keeping all and half its speed off
                    // the surface bounced once, and the recorded shot kept more
                    // of its speed along it than a second bounce would leave.
                    // A floor a chunk skids on turns both several times a tick.
                    const bool once = both && scaledSquared > 0 && all[0].bounces == start.bounces + 1 &&
                                      half[0].bounces == start.bounces + 1 &&
                                      alongOf(velocity, scaled) > alongOf(all[0].velocity, scaled) * (1 + kind.bounceKeep) / 2;
                    if (s.raised && !buried && once && uworld::length(start.velocity) >= SETTLING) {
                        const double draw = 1 - uworld::dot(all[0].velocity - velocity, scaled) / scaledSquared;
                        // A unit a second of the speed the draw scales.
                        const double slack = MAX_VELOCITY_ERROR / std::sqrt(scaledSquared);
                        if (draw < kind.bounceOff - kind.bounceOffRandom - slack ||
                            draw > kind.bounceOff + kind.bounceOffRandom + slack)
                            outOfRange(where);
                        const auto drawn = with(std::clamp(draw, 0.0, 1.0));
                        const double off = drawn.size() == 1 ? uworld::length(drawn[0].location - at) : 0;
                        if (off > e.bounce) e.bounce = off, e.bounceAt = where;
                        if (detail && off > MAX_POSITION_ERROR)
                            std::cout << "  " << where << ": draw " << draw << " of " << std::sqrt(scaledSquared) << ", "
                                      << (drawn.size() == 1 ? str(drawn[0].location) + " v " + str(drawn[0].velocity) : "gone")
                                      << " | " << str(at) << " v " << str(velocity) << " off " << off << "\n";
                    }
                    shot.location = at;
                    shot.velocity = velocity;
                }
            }
            s.bounces = shot.bounces;
            s.rows[tick + 1] = shot;
            if (s.raised) s.rows[tick + 1].location.z -= firerHover;
        }
    }

    if (detail) {
        for (const auto t : ourSpends) std::cout << "  our spend " << t << "\n";
        for (const auto t : theirSpends) std::cout << "  their spend " << t << "\n";
        for (const Hit& h : ourHits)
            std::cout << "  our hit " << h.tick << " on " << h.victim << ": " << h.damage << " v " << str(h.velocity) << "\n";
        for (const Hit& h : theirHits)
            std::cout << "  their hit " << h.tick << " on " << h.victim << ": " << h.damage << " v " << str(h.velocity) << "\n";
        for (const OurShot& s : ours) {
            std::cout << "  our shot " << set.projectiles[s.kind].name << " from " << s.first << " matched "
                      << (s.recorded >= 0 ? theirOrder[static_cast<std::size_t>(s.recorded)] : "-") << "\n";
            for (const auto& [tick, shot] : s.rows) {
                std::cout << "    " << tick << " " << str(shot.location) << " v " << str(shot.velocity);
                if (s.recorded >= 0)
                    for (const auto& [t, p] : theirs.at(theirOrder[static_cast<std::size_t>(s.recorded)]).rows)
                        if (t == tick)
                            std::cout << " | " << str(vec(p.location) - Vec3{0, 0, firerHover}) << " v "
                                      << str(vec(p.velocity));
                std::cout << "\n";
            }
        }
    }
    e.ourSpends = ourSpends.size();
    e.theirSpends = theirSpends.size();
    if (ourSpends.size() == theirSpends.size() || e.steady) e.spendTick = worstTick(ourSpends, theirSpends);
    // A launch a tick from the original's flies frames of other lengths, so
    // its shots reach a body over other ticks than the original's did. On
    // each side, the hits on a body by that launch's shots alone are one
    // hit: damage summed, and the velocity after the last less the fall
    // between the first and the last (a push lifts the body off the floor).
    // Our shot's last row is keyed by the tick it ended in; a recorded
    // one's hit is logged a row after its last.
    std::set<std::int64_t> lateLaunches;
    for (const OurShot& s : ours)
        if (s.late != 0 && s.recorded >= 0) lateLaunches.insert(s.first);
    for (const std::int64_t launch : lateLaunches) {
        std::set<std::int64_t> ourEnds, ourOthers, theirEnds, theirOthers;
        std::set<std::string> launchedNames;
        for (const OurShot& s : ours) {
            if (s.rows.empty()) continue;
            (s.first == launch ? ourEnds : ourOthers).insert(s.rows.rbegin()->first);
            if (s.first == launch && s.recorded >= 0) launchedNames.insert(theirOrder[static_cast<std::size_t>(s.recorded)]);
        }
        for (const auto& [name, t] : theirs)
            if (!t.rows.empty()) (launchedNames.contains(name) ? theirEnds : theirOthers).insert(t.rows.back().first + 1);
        // The frames the body fell through between two hits: ours ticks
        // after the first, a logged hit's frame is the row before it.
        const auto ourFall = [&rows](std::int64_t a, std::int64_t b) {
            double t = 0;
            for (std::int64_t k = a + 1; k <= b; ++k) t += rows[static_cast<std::size_t>(k)].dt;
            return t;
        };
        const auto theirFall = [&rows](std::int64_t a, std::int64_t b) {
            double t = 0;
            for (std::int64_t k = a; k < b; ++k) t += rows[static_cast<std::size_t>(k)].dt;
            return t;
        };
        const auto merge = [](std::vector<Hit>& hits, const std::set<std::int64_t>& ends,
                              const std::set<std::int64_t>& others, const auto& fall) {
            for (int victim = 0; victim < 2; ++victim) {
                std::vector<std::size_t> group;
                for (std::size_t i = 0; i < hits.size(); ++i) {
                    const Hit& h = hits[i];
                    if (h.victim == victim && ends.contains(h.tick) && !others.contains(h.tick) && !h.traced &&
                        !h.burst && !h.lost)
                        group.push_back(i);
                }
                if (group.size() < 2) continue;
                Hit& one = hits[group.front()];
                const Hit& last = hits[group.back()];
                one.velocity = last.velocity;
                one.velocity.z -= uworld::MoveRules{}.gravity.z * fall(one.tick, last.tick);
                for (std::size_t g = 1; g < group.size(); ++g) one.damage += hits[group[g]].damage;
                for (std::size_t g = group.size() - 1; g >= 1; --g)
                    hits.erase(hits.begin() + static_cast<std::ptrdiff_t>(group[g]));
            }
        };
        merge(ourHits, ourEnds, ourOthers, ourFall);
        merge(theirHits, theirEnds, theirOthers, theirFall);
    }

    e.ourShots = ours.size();
    e.theirShots = theirOrder.size();
    e.ourHits = ourHits.size();
    e.theirHits = theirHits.size();

    // A mode drawing its spread, damage or push (SS 3 item 6) hits at
    // random: each recorded hit lands within a tick of one of our shots,
    // with damage and momentum our rule could draw. The telefrags, teleports
    // and shots after are compared on every run, drawn or not.
    e.randomHits = mode->archetype == ugame::Archetype::InstantHit &&
                   (mode->spread > 0 || mode->damageRandom > 0 || mode->pushChance > 0);
    if (e.randomHits) {
        const double least = std::trunc(std::trunc(mode->damage) * set.damageScale);
        const double most = std::trunc(std::trunc(mode->damage + mode->damageRandom) * set.damageScale);
        for (const Hit& h : theirHits) {
            std::int64_t nearest = 1000000;
            for (const std::int64_t spend : ourSpends) nearest = std::min(nearest, ticksFrom(spend, h.tick));
            e.hitTick = std::max(e.hitTick, nearest);
            if (h.damage < least || h.damage > most) outOfRange("damage at tick " + std::to_string(h.tick));
        }
        for (const auto& d : recording.damage) {
            const double m = uworld::length(vec(d.momentum));
            const double off = std::min(std::abs(m - mode->momentum), std::abs(m - mode->momentum * mode->pushScale));
            if (off > 1) outOfRange("momentum at tick " + std::to_string(d.tick));
        }
    } else {
        // Hits, in order: tick, damage, the victim's velocity after. One blast
        // hurts its bodies in no order the recording keeps: within a tick, by victim.
        const auto byTickThenVictim = [](const Hit& a, const Hit& b) {
            return a.tick != b.tick ? a.tick < b.tick : a.victim < b.victim;
        };
        std::ranges::stable_sort(ourHits, byTickThenVictim);
        std::ranges::stable_sort(theirHits, byTickThenVictim);
        e.waves = launched.contains("redeemer-shell") || launched.contains("guided-shell");
        for (std::size_t i = 0; i < std::min(ourHits.size(), theirHits.size()); ++i) {
            const Hit& a = ourHits[i];
            const Hit& b = theirHits[i];
            const std::string at = "tick " + std::to_string(b.tick);
            e.hitTick = std::max(e.hitTick, ticksFrom(a.tick, b.tick));
            if (std::abs(a.damage - b.damage) > e.damage) e.damage = std::abs(a.damage - b.damage), e.damageAt = at;
            // UTA-0465: a wave's push on a body landing or at a wall is not compared (the allowance above).
            if (e.waves && b.unsettled) continue;
            // Where ours burst, the pieces' drawn pushes are left out on both
            // sides; their count is in the damage.
            const double off = a.burst ? uworld::length((a.velocity - a.pieces) - (b.velocity - b.pieces))
                                       : uworld::length(a.velocity - b.velocity);
            // A push the original dropped is compared as it logged it, less a
            // tick's gravity (the allowance above).
            const auto frame = static_cast<std::size_t>(std::clamp<std::int64_t>(b.tick - 1, 0, static_cast<std::int64_t>(rows.size()) - 1));
            const double v = b.lost ? std::max(0.0, off - std::abs(uworld::MoveRules{}.gravity.z) * rows[frame].dt) : off;
            if (v > e.velocity) e.velocity = v, e.velocityAt = at;
        }
    }

    // UTA-0466: telefrags by tick; teleports by the player's jumps between rows.
    {
        std::vector<std::int64_t> theirGibTicks;
        for (std::size_t k = 1; k < recording.target.size(); ++k)
            if (recording.target[k].health <= ugame::GIBBED_HEALTH && recording.target[k - 1].health > ugame::GIBBED_HEALTH)
                theirGibTicks.push_back(static_cast<std::int64_t>(k));
        e.ourGibs = ourGibTicks.size();
        e.theirGibs = theirGibTicks.size();
        for (std::size_t i = 0; i < std::min(ourGibTicks.size(), theirGibTicks.size()); ++i)
            e.gibTick = std::max(e.gibTick, std::abs(ourGibTicks[i] - theirGibTicks[i]));
        for (std::size_t k = 1; k < rows.size(); ++k)
            if (uworld::length(vec(rows[k].location) - vec(rows[k - 1].location)) > TELEPORT_JUMP) ++e.theirTeleports;
    }

    // Shots: each matched pair's start and flight.
    for (const OurShot& s : ours) {
        if (s.recorded < 0) continue;
        const std::string& name = theirOrder[static_cast<std::size_t>(s.recorded)];
        const RecordedShot& t = theirs.at(name);
        e.shotTick = std::max(e.shotTick, std::abs(s.late));
        // A launch within INV-6's tick of ours is judged above; its flight
        // is then compared age for age, not row for row.
        const std::int64_t late = s.late;
        bool first = true;
        for (const auto& [tick, p] : t.rows) {
            const auto row = s.rows.find(tick - late);
            if (row == s.rows.end()) continue;
            Vec3 want = vec(p.location);
            want.z -= firerHover;
            const double d = uworld::length(row->second.location - want);
            const std::string at = name + " tick " + std::to_string(tick);
            if (first && d > e.spawn) e.spawn = d, e.spawnAt = at;
            if (row->second.stuck) {
                if (d > e.rest) e.rest = d, e.restAt = at;
            } else if (d > e.flight) {
                e.flight = d, e.flightAt = at;
            }
            first = false;
        }
    }
    e.unmatched = static_cast<std::size_t>(std::ranges::count(claimed, false));
    return e;
}

} // namespace

TEST_CASE("UTA-0019 INV-6: the stock set matches the original's weapon runs on DM-Deck16][", "[real][weapons]") {
    const char* recordings = std::getenv("UTA_WEAPON_RECORDINGS");
    INFO("UTA_WEAPON_RECORDINGS names a ut-record weapon run's directory");
    REQUIRE(recordings != nullptr);
    const fs::path directory(recordings);

    const auto set = ugame::load(ugame::shippedDirectory() / "stock.weapons");
    REQUIRE(set.has_value());
    uta::ubundle::Collision collision;
    collision.level = uta::test::real::levelTreeOf(fs::path(UTA_UT_INSTALL_DIR) / "Maps" / "DM-Deck16][.unr");
    auto built = uworld::BodyWorld::build(collision, {});
    REQUIRE(built.has_value());

    const auto runs = runsOf(directory);
    REQUIRE(!runs.empty());
    for (const Run& r : runs) {
        std::ifstream file(directory / (r.name + "-" + r.rate + ".utarec"));
        INFO(r.name << " at " << r.rate << " fps");
        REQUIRE(file.good());
        const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        const auto recording = uta::test::readMovementRecording(text);
        REQUIRE(recording.has_value());
        const Errors e = replay(*built, *set, *recording, r.timed);
        std::cout << "UTA-0019 " << r.name << " " << r.rate << (r.timed ? "" : " (missed)") << ": spends "
                  << e.ourSpends << "/" << e.theirSpends << " off " << e.spendTick << ", shots " << e.ourShots << "/"
                  << e.theirShots << " off " << e.shotTick << " unmatched " << e.unmatched << ", hits " << e.ourHits
                  << "/" << e.theirHits << " off " << e.hitTick << ", damage " << e.damage << " (" << e.damageAt
                  << "), velocity " << e.velocity << " (" << e.velocityAt << "), spawn " << e.spawn << " ("
                  << e.spawnAt << "), flight " << e.flight << " (" << e.flightAt << "), bounce " << e.bounce << " ("
                  << e.bounceAt << ")"
                  << (e.randomHits ? ", hits drawn" : "") << ", out of range " << e.outOfRange << " ("
                  << e.outOfRangeAt << "), rest " << e.rest << " (" << e.restAt << "), gibs " << e.ourGibs << "/"
                  << e.theirGibs << " off " << e.gibTick << ", teleports " << e.ourTeleports << "/" << e.theirTeleports
                  << " landing " << e.teleport << " (" << e.teleportAt << ")\n";
        const bool hover = std::ranges::find(HOVER_RUNS, r.name) != HOVER_RUNS.end();
        const double damageError = hover ? HOVER_DAMAGE_ERROR : e.waves ? WAVE_DAMAGE_ERROR : 0;
        const double velocityError = hover ? HOVER_VELOCITY_ERROR : e.waves ? WAVE_VELOCITY_ERROR : MAX_VELOCITY_ERROR;
        const std::int64_t tickError = e.steady ? STEADY_TICK_ERROR : MAX_TICK_ERROR;
        // A mode that sleeps may fire one more or one fewer (the allowance above).
        const bool loose = e.steady || (e.waves && !r.timed); // UTA-0465: a wave's hits at a missed rate
        const auto counts = [loose](std::size_t ours, std::size_t theirs) {
            return ours == theirs || (loose && (ours + 1 == theirs || theirs + 1 == ours));
        };
        CHECK(e.outOfRange == 0);
        if (!e.randomHits) CHECK(counts(e.ourHits, e.theirHits));
        CHECK(counts(e.ourShots, e.theirShots));
        CHECK(e.unmatched <= (e.steady && e.ourShots != e.theirShots ? 1u : 0u));
        CHECK(e.damage <= damageError);
        CHECK(e.velocity <= velocityError);
        CHECK(e.spawn <= MAX_POSITION_ERROR);
        CHECK(e.flight <= MAX_POSITION_ERROR);
        CHECK(e.rest <= MAX_REST_ERROR);
        CHECK(e.bounce <= MAX_POSITION_ERROR);
        CHECK(e.ourGibs == e.theirGibs);
        CHECK(e.ourTeleports == e.theirTeleports);
        CHECK(e.teleport <= MAX_POSITION_ERROR);
        if (r.timed) {
            CHECK(counts(e.ourSpends, e.theirSpends));
            CHECK(e.spendTick <= tickError);
            CHECK(e.shotTick <= tickError);
            CHECK(e.hitTick <= tickError);
            CHECK(e.gibTick <= MAX_TICK_ERROR);
        }
    }
}
