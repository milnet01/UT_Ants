// A weapon set: a hand-editable text file of weapon definitions --
// docs/specs/UTA-0019-weapon-set.md SS 4.2 and SS 4.4.
//
// A definition is numbers plus one of a few firing archetypes. A new weapon
// built from existing archetypes is a new file, not new code; a new
// archetype is a code change. Units are UT99's: unrealunits, game seconds,
// and angle units, 65536 to a turn.

#pragma once

#include "core/Error.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace uta::ugame {

/// The newest weapon-set version this game reads and writes.
inline constexpr std::uint32_t WEAPON_SET_VERSION = 2;

/// SS 4.4: the behaviours that genuinely differ. Throw and Teleport are the
/// Translocator's two modes (SS 4.10); Guide is the Redeemer's alt (SS 4.11).
/// WeaponSet.cpp names each value by its place: a new one goes in its name table too.
enum class Archetype : std::uint8_t { InstantHit, Projectile, Beam, Melee, Throw, Teleport, Guide };

/// What charging scales: the damage and momentum of an instant hit, a melee
/// or a projectile mode's shots (their splash too, and its radius where the
/// kind caps it), or how many projectiles a projectile mode spawns.
/// WeaponSet.cpp names each value by its place: a new one goes in its name table too.
enum class ChargeScales : std::uint8_t { Damage, Count };

/// SS 4.4's charge modifier: held to build up, fired on release. A count
/// charge also fires once its count is loaded or its ammo is spent. The
/// press spends the mode's `ammo`.
///
/// Continuous (`step` 0): the effect is `min + (max - min) * min(held /
/// time, 1)` times the mode's, and a count charge spends the rest of its
/// rounds when it fires. Stepped: each time the hold since the last step
/// passes `step`, one more `ammo` is spent and the charge grows -- a count
/// charge by one projectile, a damage charge by that hold, as UT_BioRifle and
/// UT_Eightball load (SS 4.9). The press's own tick counts toward the first
/// step. A count charge's hold past a step counts toward the next (its
/// animation runs on); a damage charge's starts again from nothing
/// (UT_BioRifle's Count).
struct Charge {
    double time = 1;      ///< seconds from empty to full
    double min = 1, max = 1;
    double step = 0;      ///< seconds a step takes; 0 for a continuous charge
    double stepLast = 0;  ///< seconds the step that fills a count takes; 0 for `step`
    ChargeScales scales = ChargeScales::Damage;
    bool operator==(const Charge&) const = default;
};

/// SS 3 item 6: behaviour of the original's no key can say, by name. Each
/// belongs to one archetype; Fire.cpp holds what each does.
/// WeaponSet.cpp names each value by its place: a new one goes in its name table too.
enum class FireRule : std::uint8_t {
    None,
    RocketFan,      ///< projectile: UT_Eightball's rockets, around a circle and fanned in yaw
    GrenadeCluster, ///< projectile: UT_Eightball's grenades, around a wider circle, each turned at random
    Hammer,         ///< melee: ImpactHammer's charge -- touch fires past a charge of 1, a surface counts it as 1
    FlakSpread,     ///< projectile: UT_FlakCannon's chunks, each from its own fixed place beside the start
};

/// One fire mode: a `[fire WEAPON primary|alt]` section. Which of the
/// archetype-specific fields mean anything depends on `archetype`; the
/// parser refuses another archetype's key.
struct FireMode {
    Archetype archetype = Archetype::InstantHit;
    /// Where the shot starts from the eye, turned by the aim: forward,
    /// right, up. The weapon's view offset plus the part of its fire offset
    /// the original's class adds (SS 4.9).
    std::array<double, 3> offset{};
    double refire = 0;        ///< game seconds between shots while held
    /// Added once, after a shot fired from idle: the firing animation's
    /// blend-in, or below 0 a first interval shorter than the rest (ChainSaw).
    double refireLead = 0;
    double windUp = 0;        ///< game seconds from a press at idle to its shot, which a release does not stop
    std::uint32_t ammo = 0;   ///< spent per shot; per `ammoEvery` for a beam
    std::uint32_t pressAmmo = 0; ///< spent by the press that starts a wind-up or a beam, with no shot
    /// A hold on a wound-up mode presses again this often, counted from its
    /// press: it pays `pressAmmo` and winds up again. 0 for never.
    double repress = 0;
    /// A hold on a wound-up mode fires every `spinRefire` until it has been
    /// held this long, and every `refire` from the shot after. 0 for no spin-up.
    double spinUp = 0;
    double spinRefire = 0;
    std::uint32_t spread = 0; ///< the cone's half-angle, in angle units
    /// The cone widens this much a shot since both triggers were last up,
    /// to `spreadMax` (Enforcer.AltFiring's AltAccuracy). 0 for never.
    std::uint32_t spreadGrow = 0;
    std::uint32_t spreadMax = 0;
    std::optional<Charge> charge;
    double damage = 0;   ///< instant-hit, melee; per second for a beam
    double momentum = 0; ///< instant-hit, melee (below 0 pulls); per second for a beam
    double range = 0;    ///< instant-hit, beam, melee
    double hitEvery = 0; ///< beam: seconds of hold it stores on a body before it hurts; 0 every tick
    double ammoEvery = 1; ///< beam: seconds of hold that spend `ammo`
    double extend = 0;    ///< beam: units a second it grows from nothing to `range`; 0 for at once
    double firstHit = 0;  ///< beam: seconds of hold a body takes as the beam first touches it
    std::uint32_t pellets = 1;            ///< instant-hit
    std::uint32_t damageRandom = 0;       ///< instant-hit: a whole number from 0 to this, added
    double pushChance = 0;                ///< instant-hit: of hits whose momentum is scaled by `pushScale`
    double pushScale = 1;                 ///< instant-hit
    std::optional<double> headDamage;     ///< instant-hit: a head hit's damage, in place of `damage`
    double headMomentum = 0;              ///< instant-hit: a head hit's momentum, with `headDamage`
    std::string projectile;               ///< projectile: the kind it spawns
    std::uint32_t count = 1;              ///< projectile
    double spiralRadius = 0;              ///< projectile: its start circles the offset at this radius
    std::uint32_t spiralTurn = 0;         ///< projectile: angle units round that circle a shot of one hold
    /// projectile: UT_Eightball's lock (UTA-0468). The kind it fires at a
    /// body the weapon is locked on; empty for a mode that never locks.
    /// While idle, the weapon looks for a body every `lockEvery`: the one
    /// nearest the aim, within `lockAim` of it (a cosine) and `lockRange` of
    /// the shot's start, in sight. The same body twice running locks it.
    std::string lockProjectile;
    double lockEvery = 0;
    double lockAim = 0;
    double lockRange = 0;
    /// A doubled weapon's guns (UTA-0468): the spread, growth and most of
    /// each, in place of `spread`, `spreadGrow` and `spreadMax`.
    std::uint32_t doubleSpread = 0, doubleSpreadGrow = 0, doubleSpreadMax = 0;
    double momentumSide = 0;              ///< melee: momentum along the firer's right; below 0, its left
    bool rangeFromBody = false;           ///< melee: `range` runs from the firer's centre, not the shot's start
    double selfMomentum = 0;              ///< melee: pushes the firer back off a surface
    double selfDamage = 0;                ///< melee: what a surface hit costs the firer
    double reach = 0;                     ///< melee: no body farther than this from the firer is hurt; 0 any
    double distanceScale = 0;             ///< melee: the effect x the hit's distance / this; 0 none
    /// melee: shots in flight nearer the firer's centre than this are turned
    /// aside (ImpactHammer.TraceAltFire); 0 for none. Only those in sight,
    /// whose direction from the centre has at least `deflectCone` along the
    /// aim; each is pushed `deflectPush` less its distance along the firer's
    /// right, to the side it already heads, keeping its speed.
    double deflectRadius = 0;
    double deflectCone = 0;
    double deflectPush = 0;
    /// throw (SS 4.10): one disc of `projectile` at a time. Its direction is
    /// the aim, its upward part raised by `liftShare` of what it lacks of
    /// straight up. With the disc out longer than `recallAfter`, a press
    /// recalls it. A throw waits until `rethrow` has passed since the last
    /// throw's time plus `throwWait`, or since the last recall.
    double liftShare = 0;
    double rethrow = 0;
    double throwWait = 0;
    double recallAfter = 0;
    /// teleport (SS 4.10): the thrower arrives this far above a resting disc.
    double landUp = 0;
    /// guide (SS 4.11): launches one `projectile` its firer steers. A press
    /// of either trigger `arm` seconds after the launch blows it up; once it
    /// is gone the weapon waits `recover` before it fires again.
    double arm = 0;
    double recover = 0;
    FireRule rule = FireRule::None;       ///< `rule`: a named behaviour of the archetype
    /// UTA-0467 SS 4.2, each a baked sound's path or empty: played once a
    /// shot; looped while the mode sounds (ugame::loopingMode); played once
    /// when that loop stops.
    std::string sound, loopSound, endSound;
    bool operator==(const FireMode&) const = default;
};

struct Weapon {
    std::string name;      ///< lower-case kebab words, unique in the set
    std::string className; ///< the UT99 class it stands for, `package.class`, folded
    std::uint32_t slot = 0; ///< its number key, 0 to 9; ties order by file order
    std::uint32_t ammoMax = 0, ammoStart = 0;
    /// UTA-0501: a switch is two waits, each ended at a tick, as the
    /// original's DownWeapon and Active states are: the weapon in hand goes
    /// down for its `putDown`, then the new one comes up for its `bringUp`,
    /// and then, above 0, its `postSelect` (the Flak Cannon's loading).
    double putDown = 0, bringUp = 0, postSelect = 0;
    /// UTA-0502: how much of its select animation it runs a second, which
    /// times a switch asked for while it comes up; 0 for 1 / `bringUp`.
    double selectRate = 0;
    /// UTA-0468: above 0, a second copy doubles it, as the Enforcer's slave.
    /// The second gun fires each mode this long after the first gun's shot
    /// or wind-up, from the other side, sharing the ammo.
    double doubleDelay = 0;
    std::string selectSound; ///< played when a switch brings it up; a baked sound's path or empty
    /// SS 4.10: both triggers held at a look bring back the weapon in hand
    /// before this one came up (Translocator.ReturnToPreviousWeapon).
    bool bothBack = false;
    FireMode primary;
    std::optional<FireMode> alt;
    bool operator==(const Weapon&) const = default;

    /// Fire mode `which`, as a Cue numbers it: 0 the primary, 1 the alt;
    /// null for an alt it lacks or any other number.
    [[nodiscard]] const FireMode* fireMode(int which) const {
        return which == 0 ? &primary : which == 1 && alt ? &*alt : nullptr;
    }
};

/// What a projectile does on striking a surface or a body. Settle is the
/// Translocator's disc (SS 4.10).
/// WeaponSet.cpp names each value by its place: a new one goes in its name table too.
enum class Strike : std::uint8_t { Explode, Bounce, Stick, Split, Settle };

/// UTA-0470: the colours an explosion is drawn in. It changes nothing the
/// game decides.
enum class BlastLook : std::uint8_t { Fire, Shock, Slime };

struct Projectile {
    std::string name;
    double speed = 0, radius = 0;
    /// Its cylinder's half-height, swept against the level; 0 for `radius`.
    double halfHeight = 0;
    double gravity = 0; ///< of the world's gravity, gained before a tick's move: 0 flies straight
    double gravityAfter = 0; ///< of the world's gravity, gained after a tick's move
    double acceleration = 0;   ///< along its launch direction, per second squared
    double maxSpeed = 0;       ///< what acceleration stops at; 0 for no limit
    double lift = 0;           ///< added upward at launch
    double inherit = 0;        ///< of the firer's velocity along the aim, added at launch
    double speedRandom = 0;    ///< a launch speed from `speed` less this to `speed` plus this
    std::uint32_t turnRandom = 0; ///< its yaw and pitch each turned by up to this, angle units
    double lifetime = 0; ///< 0, only for a kind that settles: it lasts
    double lifetimeRandom = 0; ///< a lifetime from `lifetime` less this to `lifetime` plus this
    bool expireExplodes = false; ///< at the end of its lifetime: explodes, else vanishes
    double expireUp = 0;         ///< exploding at the end of its lifetime: this far above the shot
    double damage = 0, momentum = 0;
    double splashRadius = 0; ///< 0 hits only what it strikes
    double splashRadiusMax = 0; ///< above 0: the radius grows by a charge's scale, up to this
    /// Striking a body, the blast centres where its whole move this tick
    /// ends (the script's `Location`), not where it met the body.
    bool splashFromMoved = false;
    /// Striking a body hits that body alone, along its flight; the blast
    /// is for the level only (Razor2Alt).
    bool bodyDirect = false;
    double splashUpMax = 1; ///< the blast's push direction's upward part, at most this
    Strike strike = Strike::Explode;
    std::uint32_t bounces = 0; ///< bounce: before it explodes; then it explodes
    double bounceKeep = 0;     ///< bounce: of its speed along the surface, kept per bounce
    double bounceOff = 0;      ///< bounce: of its speed off the surface, kept per bounce: the middle of a draw
    double bounceOffRandom = 0; ///< bounce: kept from `bounceOff` less this to `bounceOff` plus this
    /// bounce: from its first bounce it falls at this of the world's gravity,
    /// in place of `gravity`, and in that bounce's tick moves a whole tick more.
    std::optional<double> bounceGravity;
    double fuse = 0;           ///< stick: seconds stuck before it explodes
    /// settle (SS 4.10): instant hits and splashes meet it. Each knocks it
    /// into flight at momentum / `mass`, and adds its damage to its
    /// disruption; past `disrupt`, its thrower dies on going to it or
    /// recalling it. 0 for a kind nothing meets.
    double mass = 0;
    double disrupt = 0;
    std::string splitInto;     ///< split: the kind it breaks into, after exploding
    std::uint32_t splitCount = 0;
    std::uint32_t splitSpread = 0; ///< split: the pieces' cone, angle units
    std::string combo;         ///< what an instant hit on it sets off; empty for none
    /// UTA-0468, UT_SeekingRocket: every `seekEvery` of flight it turns
    /// towards the body it was fired at, half its speed's worth, while that
    /// body is ahead of the way it first flew; its acceleration becomes
    /// `seekAcceleration` along its new heading. 0 for a shot that never seeks.
    double seekEvery = 0;
    double seekAcceleration = 0;
    /// SS 4.11, GuidedWarshell.MoveRocket: each tick its velocity gains the
    /// steering direction x `steer` x the tick, then is set to `steerSpeed`
    /// along the sum. The steering yaw stays within `steerLead` of its
    /// heading. 0 for a shot nobody steers.
    double steer = 0;
    double steerSpeed = 0;
    std::uint32_t steerLead = 0;
    /// SS 4.11, WarShell.TakeDamage: a hit of more than `shotDown` bursts it,
    /// its damage a splash of `shotDownRadius`. A radius of 0: nothing does.
    double shotDown = 0;
    double shotDownRadius = 0;
    /// SS 4.11: the wave its blast starts, `waveOff` off what it struck; empty for none.
    std::string wave;
    double waveOff = 0;
    std::string sound;         ///< played where it explodes; a baked sound's path or empty
    BlastLook look = BlastLook::Fire; ///< UTA-0470: its explosion's
    bool operator==(const Projectile&) const = default;
};

/// What a combo does where it goes off: an explosion.
struct Combo {
    std::string name;
    double damage = 0, momentum = 0, splashRadius = 0;
    std::uint32_t ammo = 0; ///< what the hit setting it off spends on top of its own shot's, if there is that much
    std::string sound; ///< played where it goes off; a baked sound's path or empty
    BlastLook look = BlastLook::Fire; ///< UTA-0470
    bool operator==(const Combo&) const = default;
};

/// SS 4.11, ShockWave: a blast that spreads. Every `every` seconds of its
/// `lifetime` it reaches `scale` x (`grow` x age + `start` / (left /
/// lifetime + `edge`)). A body or shot in sight inside that, farther out
/// than the last act reached or moving in, takes `damage` less `falloff` x
/// its distance, at least 0, and gains that plus `push` as velocity, along
/// its direction from the centre with `lift` added upward; the hit's
/// momentum is `momentum` along the same.
struct Wave {
    std::string name;
    double lifetime = 0, every = 0;
    double grow = 0, start = 0, edge = 0, scale = 0;
    double damage = 0, falloff = 0, push = 0, momentum = 0, lift = 0;
    bool operator==(const Wave&) const = default;
};

struct WeaponSet {
    std::string name;
    double selfDamage = 1;  ///< of the damage the firer's own shots do it
    double damageScale = 1; ///< every hit's damage, after truncating to a whole number: hardcore's 1.5
    double headHeight = 0;  ///< of a body's half-height above its centre where its head starts
    std::vector<Weapon> weapons;
    std::vector<Projectile> projectiles;
    std::vector<Combo> combos;
    std::vector<Wave> waves;
    bool operator==(const WeaponSet&) const = default;

    [[nodiscard]] const Projectile* projectile(std::string_view name) const;
    [[nodiscard]] const Combo* combo(std::string_view name) const;
    [[nodiscard]] const Wave* wave(std::string_view name) const;
};

/// SS 4.2: strict. An unknown section or key, a repeated one, an
/// out-of-range value, a missing required key, another archetype's key, a
/// sound that is not a path and a reference to a missing name are `MalformedData` naming the line; a newer
/// version is `UnsupportedVersion`.
[[nodiscard]] Result<WeaponSet> parse(std::string_view text);

/// The canonical form; `parse(write(set))` equals `set` (INV-2).
[[nodiscard]] std::string write(const WeaponSet& set);

/// Every sound path `set` names, sorted, each once (UTA-0467 SS 4.2). The
/// baker adds these to the weapon set's sound bundle.
[[nodiscard]] std::vector<std::string> soundPaths(const WeaponSet& set);

/// The directory the game's own sets ship in, `weapons/` (SS 4.2).
[[nodiscard]] std::filesystem::path shippedDirectory();

/// Reads and parses one set file.
[[nodiscard]] Result<WeaponSet> load(const std::filesystem::path& file);

} // namespace uta::ugame
