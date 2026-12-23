// A body's movement by UT99's rules -- docs/specs/UTA-0017-movement-rules.md.
// Walking, falling, air control, jumping, dodging, friction, stepping up and
// walking off ledges. A tick takes a body's state and one input command and
// returns the next state, using BodyWorld (UTA-0457) to stop at what it hits.
//
// Every rule and constant was fitted to the original's recordings (UTA-0456)
// at 60 and 85 fps; the spec's SS 4.3 says how each was measured. Positions
// are a body's centre, in UT99's units and on its axes; time is game seconds.
//
// UTA-0022 adds three physical platforming assists the original lacks:
// coyote time, mantling and a higher step. Each is a rule that defaults off
// (docs/design.md, the movement-assist bullet), so the defaults still copy
// the original.
//
// UTA-0090 adds swimming, fitted to the recordings of tools/ut-record's
// water.txt: a body whose centre is in a water zone swims (spec SS 4.9).

#pragma once

#include "uworld/BodyCollision.h"
#include "uworld/Zones.h"

#include <cstdint>
#include <optional>

namespace uta::uworld {

enum class DodgeDir : std::uint8_t { None, Forward, Back, Left, Right };

/// One tick's movement input (design rule 12). Axes are -1 to 1; out of water
/// only their direction counts, as in the original, which accelerates at its
/// full rate whichever keys are held.
struct MoveCommand {
    double forward = 0, strafe = 0; ///< strafe is positive to the right
    std::int32_t yaw = 0;           ///< the view's, 65536 to a turn
    bool jump = false;              ///< held; a jump starts on the tick it is pressed
    bool walk = false, duck = false;
    DodgeDir dodge = DodgeDir::None; ///< a dodge asked for this tick
    std::int32_t pitch = 0;         ///< the view's, 65536 to a turn, up positive; only swimming follows it
    // UTA-0019 SS 4.6: the fire buttons, which movement ignores and ugame
    // reads, so one command still carries a tick's whole input.
    bool fire = false, altFire = false; ///< held
    std::int8_t weaponSlot = -1;    ///< a number key pressed this tick, 0 to 9; -1 for none
    std::int8_t weaponStep = 0;     ///< +1 next weapon, -1 previous, 0 neither
    // UTA-0020 SS 4.2: the weapon wheel, which ugame judges.
    bool wheelOpen = false;         ///< the weapon wheel is open this tick
    std::int8_t weaponPick = -1;    ///< a weapon picked on the wheel this tick, an index into the set; -1 for none
};

/// Mantling is UTA-0022's climb onto a ledge: up, then over, at mantleSpeed.
/// Swimming is a body whose centre is in water (UTA-0090).
enum class Physics : std::uint8_t { Walking, Falling, Mantling, Swimming };

/// Where a dodge is: none, in the air, or landed and not yet ready again.
enum class DodgeState : std::uint8_t { None, Active, Done };

struct MoveState {
    Vec3 location{}, velocity{};
    Physics physics = Physics::Walking;
    DodgeState dodge = DodgeState::None;
    double dodgeDoneTime = 0; ///< game seconds spent in DodgeState::Done
    bool jumpHeld = false;    ///< the last command's jump, so a held key jumps once
    int airJumpsUsed = 0;     ///< jumps made in the air since the body last landed
    /// UTA-0022: game seconds left in which a body that walked off a ledge
    /// may still jump as if from the floor.
    double coyoteLeft = 0;
    Vec3 mantleTo{}; ///< UTA-0022: where a Mantling body stands when the climb ends
    /// UTA-0108: the vertical velocity a fall ended with, on the tick it
    /// landed; 0 on every other tick. Taken before a dodge's landing slows it.
    double landedZ = 0;
    /// UTA-0090: seconds left treading at the surface, when a body that has
    /// bobbed out of the water still swims in all but physics: it may make a
    /// water jump. 0 for none.
    double treadLeft = 0;
};

/// The movement constants. The defaults are the player's, each from the
/// recordings' PAWN line or fitted to their rows (spec SS 4.3).
struct MoveRules {
    double groundSpeed = 400, airSpeed = 400;
    double accelRate = 2048;
    double groundFriction = 8;   ///< braking takes 2 * friction * dt of the speed a tick
    double stopSpeed = 10;       ///< braking below this stops dead
    Vec3 gravity{0, 0, -950};
    /// UTA-0684: the zone's current or wind, units a second; and the fastest a
    /// body falls in it.
    Vec3 current{};
    double terminalVelocity = 2500;
    double jumpZ = 357.5;
    double airControl = 0.35;    ///< of accelRate, in the air
    double maxStepHeight = 25;
    double walkingPct = 0.3;     ///< of speed and acceleration, walking or ducking
    double dodgeClickTime = 0.25;
    double dodgeSpeedXY = 600, dodgeSpeedZ = 210;
    double dodgeLandingKeep = 0.1; ///< of the velocity, landing from a dodge
    double dodgeDoneTime = 0.35;   ///< after a dodge lands, before the next
    double walkableFloorZ = 0.7;   ///< the least normal.z a body can stand on
    /// Jumps a body may make in the air before it lands (spec SS 4.4). The
    /// original has none, so the default copies it; ut-ants allows one.
    int airJumps = 0;
    // UTA-0022's physical platforming assists. Each is 0, off, by default;
    // a server turns one on (docs/design.md rule 14).
    /// Game seconds after walking off a ledge in which a jump still starts
    /// as from the floor, using no air jump.
    double coyoteTime = 0;
    /// How far above the feet a ledge may be for a falling body, holding
    /// jump and pushing into its wall, to climb onto it.
    double mantleHeight = 0;
    double mantleSpeed = 250; ///< the climb's speed, up and then over
    /// Added to maxStepHeight when walking up a step. maxStepHeight is the
    /// original's own, always on; stepping down keeps it.
    double extraStepHeight = 0;
    /// UTA-0108: whether a hard landing hurts (ugame::landingDamage). On, as
    /// in the original, by default; a server turns it off.
    bool landingDamage = true;
    // UTA-0090: swimming (spec SS 4.9).
    double waterSpeed = 200;
    double swimForwardAccel = 1200; ///< along the view, pitch included
    double swimSideAccel = 600;     ///< strafing, and straight up on jump or down on duck
    double fluidFriction = 1.2;
    double buoyancy = 0.99;         ///< the share of gravity water carries: Pawn.Buoyancy over Mass
    double treadTime = 0.7;         ///< PlayerSwimming's timer, after bobbing out of the water
};

/// UTA-0684: `rules` with the gravity and frictions of the zone `at` is in,
/// which the zone's own values replace; `rules` as given where it is in none.
/// `tick` does this itself, for each part of the tick.
[[nodiscard]] MoveRules rulesAt(const MoveRules& rules, const ZoneWorld* zones, const Vec3& at);

/// UTA-0022: the values the assists are turned on at.
inline constexpr double COYOTE_TIME_ON = 0.1;
inline constexpr double MANTLE_HEIGHT_ON = 64;
inline constexpr double EXTRA_STEP_HEIGHT_ON = 20;

/// The next state: `command` applied to `state` over `dt` game seconds. A
/// pure function. A body that starts inside something does not move. It keeps
/// its physics, except that a dodge or a jump from walking still starts a
/// fall, and a climb that starts inside falls. Without `zones` nothing is water.
[[nodiscard]] MoveState tick(const BodyWorld& world, const BodySize& size, const MoveRules& rules,
                             const MoveState& state, const MoveCommand& command, double dt,
                             const ZoneWorld* zones = nullptr);

/// Pawn.AddVelocity: above this upward speed, a push's upward part is halved.
inline constexpr double PUSH_FAST_RISE = 380;

/// UTA-0019 SS 4.6: `velocity` added to a body, as the original's
/// AddVelocity does; a walking or mantling body is lifted into Falling, with
/// no coyote time left, and a swimming one swims on. A pure function.
[[nodiscard]] MoveState push(const MoveState& state, const Vec3& velocity);

/// UTA-0021 SS 4.2: where a falling body first lands -- its centre on that tick.
struct Landing {
    Vec3 location{};
    int ticks = 0; ///< ticks from the state given until it lands
};

/// Ticks looked ahead for a landing: two seconds at TICKS_PER_SECOND.
inline constexpr int LANDING_HORIZON_TICKS = 170;

/// UTA-0021 SS 4.2: where `state` first turns Walking if `command` is held
/// every tick, with its jump and dodge cleared, `dt` game seconds a tick;
/// nullopt when `state` is not Falling, or it meets water first, or no landing
/// comes within `maxTicks`.
/// A pure function: the arc is `tick` itself, so it cannot drift from it.
[[nodiscard]] std::optional<Landing> projectLanding(const BodyWorld& world, const BodySize& size,
                                                    const MoveRules& rules, const MoveState& state,
                                                    const MoveCommand& command, double dt,
                                                    int maxTicks = LANDING_HORIZON_TICKS,
                                                    const ZoneWorld* zones = nullptr);

/// The direction keys held on one tick.
struct DirectionKeys {
    bool forward = false, back = false, left = false, right = false;
};

/// Turns direction-key presses into dodges: a second press of the same key
/// inside clickTime of the first, as the original's PlayerPawn does.
class DoubleTap {
public:
    explicit DoubleTap(double clickTime = MoveRules{}.dodgeClickTime) noexcept : clickTime_(clickTime) {}

    /// This tick's keys and `dt`; returns the dodge a second press makes.
    /// While `ready` is false (a dodge in the air or just landed) presses are
    /// forgotten, so no dodge chains off another.
    [[nodiscard]] DodgeDir update(const DirectionKeys& held, double dt, bool ready) noexcept;

private:
    double clickTime_;
    DodgeDir pending_ = DodgeDir::None; ///< the first press waiting for its second
    double left_ = 0;                   ///< of clickTime, for pending_
    DirectionKeys was_{};
};

/// Whether a body may start a dodge: DoubleTap's `ready`.
[[nodiscard]] inline bool dodgeReady(const MoveState& state) noexcept {
    return state.dodge == DodgeState::None;
}

} // namespace uta::uworld
