<!-- ants-spec-format: 1 -->
# UTA-0019 — the core weapon set, as data

**Status:** accepted (2026-11-11), unreviewed. Contract reviews are cancelled for this project (`CLAUDE.md` § Contract reviews); building it is the reviewer.
**Kind:** implement.
**Source:** ROADMAP UTA-0019 (design-2026-09-03; § 3 answered by the user 2026-11-11).
**Blocker for:** UTA-0020, UTA-0029.

**Layman:** The guns. Each one is a block of numbers in a text file, so a different set, such as your super weapons, is a different file rather than new code. You can fire all of them in the map launcher, drawn as simple stand-in shapes until the real models and sounds arrive.

## 1. Goal

A new part, `ugame`, reads a **weapon set**: a hand-editable text file
of weapon definitions. A definition is numbers — damage, refire time,
projectile, spread, ammo — plus one of a few **firing archetypes** for
behaviour that genuinely differs (`docs/design.md` § Weapons, monsters
and pickups are data, not code). `ugame`'s tick fires them on UT99's
rules, measured from the original as UTA-0017 measured movement. The
game ships the stock set. `ut-ants`' walking mode carries every stock
weapon, draws shots and projectiles as stand-in shapes, and can drop
target dummies to shoot.

## 2. Problem

1. **Nothing can be fired or hurt.** There is no health, damage or
   inventory anywhere in `src/`. `uworld::MoveCommand` carries no fire
   button and no pitch. `uinput::Action` has no Fire, AltFire or weapon
   choice.
2. **There is no `ugame`.** `docs/design.md` § The parts gives it the
   rules, weapons included, and design rule 8 makes it their only home.
3. **The renderer draws only the bake.** `urender::Renderer::draw` takes
   a bundle and a camera; the only extra is `setOverlayText`. A
   projectile or a dummy has nowhere to be drawn.
4. **Much of a UT99 weapon is script, not defaults.** `upkg` decodes a
   class's default properties (UTA-0005), so a projectile's `Speed` and
   `Damage` can be read. Refire times come from animation rates and
   instant-hit damage from function bodies, which ADR-0004 never runs.
   Those must be measured.
5. **The 0.2.0 criterion asks for it.** `docs/standards/versioning-overrides.md`:
   "Movement and core weapons measure within tolerance of UT99 (**S2**)".
   **S2** names hammer jumps and shock combos.

## 3. Scope decisions (agreed with the user)

1. **Playable, with a simple look** (user, 2026-11-11). Every weapon
   fires in `ut-ants`. Shots, projectiles, explosions and dummies are
   stand-in shapes, with a crosshair and a text readout. No sounds, no
   weapon models: those wait for `uaudio` (UTA-0056) and animated
   meshes, as their own items.
2. **The stock weapons except two** (user, 2026-11-11), by their
   Botpack class: `ImpactHammer`, `ChainSaw`, `Enforcer`,
   `UT_BioRifle`, `ShockRifle`, `PulseGun`, `ripper`, `Minigun2`,
   `UT_FlakCannon`, `UT_Eightball`, `SniperRifle`. The Redeemer
   (`WarheadLauncher`) and the Translocator each get their own item:
   neither works like a gun. Each name was checked present in the 469
   install's `System/Botpack.u` (`strings -n4 Botpack.u | grep -iw`).
3. **A weapon set is an editable file** (user, 2026-11-11), so a new set
   needs no rebuild. It uses the recipe's `.ini`-style text (UTA-0113
   § 4.2), which UT99 players already edit. No new library.
4. **The numbers are ours, measured once** (user, 2026-11-11). They are
   measured from the original and written into the shipped stock file.
   The game never reads them from a player's install, so every player
   and server plays the same set.
5. **The tolerance is UT99's** (`versioning-overrides.md`'s 0.2.0 row,
   not a choice made here): each stock mode is checked against
   recordings of the original (INV-6).
6. **Every fixed rule is copied; random parts keep the original's
   ranges** (user, 2026-11-12). Where a shot starts, a rocket's speeding
   up, a toss's lift, damage and timing all follow § 4.9. A random part,
   such as the Minigun's damage or the flak's scatter, draws from the
   original's range with the game's own generator (§ 4.5). Each
   archetype gains the keys this needs, so a new weapon is still a file.
   Behaviour no key can express, such as the rocket launcher's circle of
   rockets, is a named rule of its archetype.
7. **The sniper rifle's alt fire zooms** (user, 2026-11-12), as in the
   original: it fires nothing. The zoom is the client's (§ 4.8).

## 4. Design

### 4.1 Files

| File | Holds |
|---|---|
| `src/core/IniText.h`, `.cpp` | § 4.3's line reader, moved out of `urecipe/Recipe.cpp` |
| `src/urecipe/Recipe.cpp` | reads through `IniText`; behaviour unchanged |
| `src/ugame/WeaponSet.h`, `.cpp` | § 4.2's definitions; `parse`, `write`, `shippedDirectory()` |
| `src/ugame/Game.h`, `.cpp` | § 4.5's state and tick |
| `src/ugame/Fire.cpp` | § 4.4's archetypes |
| `src/uworld/Movement.h`, `.cpp` | § 4.6: the command gains aim and buttons; a body takes a push |
| `src/uworld/BodyCollision.h`, `.cpp` | a segment against the level and movers, if `sweep` at zero size cannot serve |
| `src/uinput/Input.h`, `.cpp` | Fire, AltFire, NextWeapon, PrevWeapon, Weapon1 to Weapon0 |
| `src/urender/Renderer.h`, stand-in shapes | § 4.8 |
| `apps/ut-ants/Walker.cpp` | § 4.8: carries the set, drops dummies |
| `weapons/stock.weapons` | the stock set, § 4.7's measured numbers |
| `tools/ut-record/` | § 4.7's weapon runs |
| `tests/unit/IniTextTest.cpp`, `WeaponSetTest.cpp`, `GameTest.cpp` | § 7 |
| `tests/real/RealWeaponTest.cpp` | INV-6 |

### 4.2 The weapon-set file

UTA-0113 § 4.2's rules hold: UTF-8, `#` comments, `[section]` headings,
`key = value`, a byte-order mark skipped, and **strict**: an unknown
section or key, a repeated one, a value out of range or a missing
required key is refused with `MalformedData` naming the line. A header
version above `WEAPON_SET_VERSION` is refused with `UnsupportedVersion`.
`write` emits a canonical form, and `parse(write(s))` equals `s`.

The shape, with values left out (§ 4.7 measures them):

```ini
ut-ants weapons 2

[set]
name = "Stock"

[weapon shock-rifle]
class = botpack.shockrifle   # the UT99 class it stands for (ADR-0004)
slot = 4                     # the number key; ties order by file order
ammo-max = …
ammo-start = …
put-down = …                 # seconds to put it down (§ 4.5)
bring-up = …                 # seconds to bring it up
post-select = …              # optional: a wait after bringing it up
select-rate = …              # optional: its select's share a second (§ 4.5)

[fire shock-rifle primary]
archetype = instant-hit
refire = …                   # game seconds between shots while held
ammo = 1
damage = …
momentum = …
spread = 0                   # UT99 angle units, 65536 to a turn

[fire shock-rifle alt]
archetype = projectile
projectile = shock-ball

[projectile shock-ball]
speed = …
radius = …
damage = …
splash-radius = …
combo = shock-combo          # an instant hit on it sets this off
```

- **Names** are lower-case kebab words, unique per kind. A `fire`,
  `projectile` or `combo` reference to a missing name is refused.
- **Units** are UT99's: unrealunits, game seconds, angle units. Decimals
  are read with `std::from_chars`.
- **`class`** maps a placed or custom UT99 weapon to a definition. A
  custom class resolves by ancestry to the nearest class a set names,
  as ADR-0004 does for monsters.
- The game reads `weapons/` from `ugame::shippedDirectory()`, found as
  `urecipe::shippedDirectory()` is (UTA-0113 § 4.3). `ut-ants
  --weapons <file>` loads another set; a missing file is refused, not
  passed over. Choosing a set per map is UTA-0029's.

### 4.3 The shared line reader

`Recipe.cpp`'s line helpers (`trimmed`, `valueOf`, `headingOf`,
`boolOf`, `numberOf` and the header check) move to `core::IniText`
unchanged, with a decimal reader added. Both formats then refuse the
same malformed line in the same words. The recipe's tests pass
unedited: the move changes no recipe's reading, so no bake name moves.

### 4.4 Firing archetypes

Each `fire` section names one archetype. Its keys are the archetype's;
another archetype's key is refused.

| Archetype | Does | Stock modes |
|---|---|---|
| `instant-hit` | a segment from the eye along the aim, plus spread; the first body or surface hit takes damage and momentum. `pellets`, `damage-random`, `push-chance`, `push-scale`, `head-damage`, `head-momentum` | Enforcer, Shock primary, Minigun, Sniper |
| `projectile` | spawns `count` projectiles of a named kind, with spread | Bio, Shock alt, Pulse primary, Ripper, Flak, Rocket |
| `beam` | a segment every tick while held, growing `extend` a second to `range`; damage per second; `hit-every` stores the hold on a body and hurts once past it; a body first touched takes `first-hit` of hold at once, and one the beam leaves takes what was stored; the press spends `press-ammo`, the hold `ammo` every `ammo-every` | Pulse alt |
| `melee` | a short segment; on a surface, pushes the firer back | Hammer, Chainsaw |

Two modifiers apply to any archetype: **`charge`**, held to build up and
fired on release (the hammer, Bio alt, the rocket launcher's loading),
and a refire held per mode. The press spends the mode's `ammo`. A
**`charge-step`** charge grows in steps: each time the hold since the
last step passes it, one more `ammo` is spent and the charge grows by one
projectile (`charge-scales = count`) or by that hold (`damage`). The
press's own tick counts toward the first step. A count charge's hold past
a step counts toward the next, and `charge-step-last` is the step that
fills its count where that differs (the rocket launcher's sixth); a damage
charge's hold starts again from nothing. A count
charge fires itself once its count is loaded or its ammo is out; a damage
charge waits for release.

**`spread-grow`** widens a mode's cone by that much each shot since both
triggers were last up, to `spread-max` (the Enforcer's alt, § 4.9).

A fire mode's **`rule`** names behaviour no key can say (§ 3 item 6). Each
rule belongs to one archetype, and `Fire.cpp` holds what it does; another
archetype's rule, or an unknown one, is refused. Projectile rules:
`rocket-fan` and `grenade-cluster` (§ 4.9, Rockets), and `flak-spread`
(§ 4.9, Flak). Melee rule:
`hammer` (§ 4.9, Hammer).

A melee mode's `momentum` may be below zero, which pulls (the Chainsaw),
and `momentum-side` pushes along the firer's right-hand axis, or its left
below zero. `range-from = body` ends a melee's trace its `range` from the
firer's centre, not from where the trace starts (the Chainsaw, both
modes; recorded 2026-11-13: a slash from the saw's side missed a body the
original hit). `refire-lead` is added once to the interval after a shot
fired from idle, and may be below zero. A melee mode may carry `self-damage`, what a surface hit costs its firer;
`reach`, past which from the firer no body is hurt; and `distance-scale`,
which scales the effect by the hit's distance over it. That distance on a
body runs its hit inset (§ 4.9) past where the trace meets it,
less a thousandth of the trace's length
(recorded 2026-11-13: every hammer alt hit lies 10.30 short of its
body's centre). Every mode has an **`offset`**: where its
shot starts from the eye, forward, right and up, turned by the aim
(§ 4.9). A projectile mode's `spiral-radius` and `spiral-turn` start each
shot of one hold that many angle units further round a circle about the
offset, the first straight above it (the Pulse Gun).

A projectile kind carries `speed`, `radius`, `gravity`, `gravity-after`,
`lifetime`, `damage`, `momentum`, `splash-radius`, and at most one
behaviour on
striking: **explode**, **bounce** (`bounces`; `bounce-keep` of its speed
along the surface; `bounce-off` of its speed off it, give or take
`bounce-off-random`; `bounce-gravity`, the gravity it falls at from its
first bounce), **stick**
(Bio's glob, exploding after `fuse`), or **split** into another kind
(the flak shell); a chain of splits that comes back to a kind already
in it is refused, since pieces fly in the tick they are born. `combo`
names what an instant hit on it sets off; a kind with `shot-down-radius` cannot have one, and is refused. A `combo`'s
`ammo` is what that hit spends on top of its own shot's, and nothing when
less is left (`ShockRifle.ProcessTraceHit`).
`expire` says whether it explodes or vanishes when its `lifetime` ends
(the grenade explodes), and `expire-up` how far above the shot that
blast goes off (`UT_Grenade.Timer`'s 16). Striking a body,
`splash-from = moved` centres the blast where the shot's whole move that tick ends, the script's
`Location` (the shock ball, Bio); the default `contact` is where it met
the body. `body-hit = direct` hits the struck body alone, along the
flight, keeping the blast for the level (the Ripper's alt).
`blast` is the colours its explosion is drawn in: `fire` (the default),
`shock` or `slime`; a `combo` takes it too (UTA-0470).
`splash-up-max` caps the upward part of each push's direction, left
unnormalised (`Razor2Alt.BlowUp`'s 0.45). `splash-radius-max` makes a
charged shot's blast as much wider as its charge makes it stronger, up to
that radius (Bio's glob, 250); without it a charge leaves the radius alone.

§ 3 item 6's launch keys: `acceleration` along the launch direction, up
to `max-speed`, which also holds a kind launched faster than it from its
first move (the ripper's blade: 1300, then 1200, recorded); `lift`, added upward; `inherit`, a share of the firer's
velocity along the aim. Each `-random` key draws a uniform value within
± its value: `speed-random` and `lifetime-random` about their key, and
`turn-random` for both the yaw and the pitch.

UTA-0468's keys. A melee mode's `deflect-radius`, `deflect-cone` and
`deflect-push` turn shots in flight aside (§ 4.9, Hammer). A projectile
mode's `lock-projectile` names the kind it fires once locked on a body,
with `lock-every`, `lock-aim` and `lock-range` (§ 4.9, Rockets). A
projectile kind's `seek-every` and `seek-acceleration` steer it at the
body it was fired at. A weapon's `double-delay` lets a second copy double
it (§ 4.9, Enforcer); each of its modes may give `double-spread`,
`double-spread-grow` and `double-spread-max`, the spread both guns use
then; `double-spread-max` left out is `spread-max`, or `double-spread`
where that is wider. A weapon that doubles may not charge or beam.

A new archetype is a code change; a new weapon built from existing
archetypes is not. That is the line § 3 item 3 draws.

### 4.5 The game state and its tick

`ugame::Game` holds the bodies, each a `uworld::MoveState`, a
`BodySize`, health and an inventory (weapon, ammo, refire and charge
timers); the live projectiles; a tick count; and one random generator,
a seeded integer generator whose state is part of the game state.

`ugame::tick(world, set, rules, game, commands, dt)` runs, per tick:
each body switches weapon and moves (`uworld::tick`); then each body
fires; then each projectile moves, sweeping its radius through the
`BodyWorld` and against body cylinders, and strikes. A projectile of
radius 0 is traced as a segment, by `BodyWorld::trace`. Then the
Redeemer's waves spread, and a body whose steered shell is gone starts
its `recover` (§ 4.11). Damage and momentum land after that, and only
the time scale below comes later. Every body moves before any
fires, so no body's place in the order changes what a shot hits.

A switch is the original's two waits, each ended on a tick (`UTA-0501`,
recorded at 30, 85 and 120 fps). The weapon in hand goes down for its
`put-down`, counted from the tick after the press. The tick that runs
out on is the first of the new weapon's `bring-up`, and that weapon is
in hand from then. A `post-select` wait, the Flak Cannon's loading,
counts from the tick after the bring-up ends. The weapon fires from the
tick after the last wait. A switch asked for while a weapon goes down
changes only what comes up. One asked for while a weapon comes up is
measured in its select: seconds up times `select-rate`, or over
`bring-up` without one. Under 0.75 the weapon goes down at once, the
wait 0.4 s times its select a tick on. At 0.75 or more the `bring-up`
ends first, and the whole `put-down` follows from the tick it runs out
on. One asked for during a `post-select` sends it down whole at once
(`UTA-0502`, recorded at 30 fps).
UTA-0020 (`docs/specs/UTA-0020-weapon-wheel.md`) adds a human body, the
time scale the tick sets last (§ 4.3 there), and a weapon picked on the
wheel (§ 4.5 there).

- **Bodies are UT99's upright cylinders** (`BodySize`). A segment or a
  projectile hits one where it enters the cylinder. A hit in its upper
  part counts as a head where the mode has `head-damage`; that
  height is `[set]`'s `head-height`, a share of the half-height above
  the centre, measured (§ 4.7).
- **Damage lands as whole numbers**, as the original's integers do:
  truncated, scaled by `[set]`'s `damage-scale` (hardcore's 1.5), and
  truncated again (§ 4.9).
- **Spread** draws from the game's generator, as angle units, turned
  into a direction through `core/Angles.h`. No platform maths: design
  rule 9 and UTA-0049's numeric contract hold for `ugame` as for
  `uworld`.
- **Self-damage and self-push** follow the original: a rocket at your
  feet and a hammer against the floor both throw you (**S2**). How
  much damage the firer takes is `[set]`'s `self-damage`, measured.
- **A body at zero health** is dead. In `ut-ants` the player respawns at
  a `PlayerStart` with the full set, and a dummy is removed.

### 4.6 The command and the push (amends UTA-0017 § 4.2)

`MoveCommand` gains `pitch` (65536 to a turn) and button bits `fire`,
`altFire`, `weaponSlot` (a number key pressed this tick, or none) and
`weaponStep` (next or previous weapon). One
command per tick still carries all input (design rule 12).
`uworld` gains a push: momentum added to a body's velocity, lifting a
walking body into `Falling` where the original does. Movement with no
push is unchanged, so UTA-0017's INV-2 replays as before.

### 4.7 Measuring the original

`ut-record` (UTA-0456) gains weapon runs: its mutator gives the player
one weapon, fires a scripted pattern at 85 fps, and logs per tick each
shot fired, each projectile's position and velocity, and each damage
taken with its momentum. A target is a stand-in pawn with health enough
never to die, at known distances. The runs cover every mode in § 3 item
2, a hammer jump, a rocket jump and a shock combo.

Each number in `stock.weapons` comes from a run, or from the class's
defaults where `upkg::effectiveDefaults` reads it. A comment on each
line says which. A number the original decides by frame rate is
recorded at more than one rate before it is trusted.

The runs are `tools/ut-record/weapons.txt`. UTA-0468 adds three
directives: `side`, the target that far to the right as well; `give`, a
second copy picked up as from the floor; and `incoming`, a projectile
the target launches at the player on tick 0, which the replay flies from
its first recorded row. The target is
`UTARecTarget`: a pawn the player's size, counted as a player and
carrying an item, so its damage passes through hardcore's scaling as an
armed opponent's does. A run at a missed frame rate (UTA-0456 INV-7)
measures damage, momentum and flight, never timing.

**The rules of § 4.9 come from the original's script.** Export it from
a copy of the install, never into this repository (ADR-0003):
`ucc-bin-amd64 batchexport ../System/Botpack.u class .uc <dir>`, run
from the copy's `System64`, and the same for `Engine.u`. A rule read
there is trusted once a recording agrees.

### 4.8 What `ut-ants` shows

- **Stand-in shapes.** The renderer gains a per-frame list of simple
  shapes in world space: spheres, lines and upright cylinders, each with
  a flat colour, depth-tested against the level. Projectiles are
  spheres, beams and instant hits short-lived lines, dummies cylinders.
- **Explosions** (UTA-0470; user, 2026-11-12) are a fireball, smoke,
  sparks and a shockwave, sized by the blast's radius, and a flash that
  lights the level. The renderer draws them from a second per-frame list.
- **A crosshair** at the screen's centre, and the overlay text gains the
  weapon's name, its ammo and the player's health. A tipped view moves
  it up, onto the aim (UTA-0021 § 4.5).
- **The walking mode carries the whole set** with full ammo. Placed
  weapon pickups wait for the game modes (UTA-0027).
- **A key drops a dummy** a few metres ahead, standing on the floor,
  with the player's size and health.
- **Y, or the pad's down, doubles the Enforcer** (UTA-0468), as picking
  up a second one does, with that one's ammo, until pickups exist
  (UTA-0027; user, 2026-11-22).
- **The sniper's zoom** narrows the view; it is the client's, not a tick
  input.

### 4.9 The original's rules

Read from the exported script (§ 4.7), 2026-11-12. "Recorded" marks a
rule a weapon run has confirmed. Class names are Botpack's unless marked
Engine.

**Damage and push** (Engine `Pawn.TakeDamage`, `Pawn.AddVelocity`;
Botpack `DeathMatchPlus.ReduceDamage`):

- Hardcore mode multiplies damage by 1.5, truncated to a whole number,
  for a victim carrying any item. Recorded: 40 takes 60, 45 takes 67.
- A push is momentum ÷ mass (100). On a walking body its upward part is
  raised to at least 0.4 of its length. Recorded.
- A push the body gave itself is scaled by 0.6.
- A push lifts a walking body into falling. Where the body already rises
  faster than 380, a push's upward part is halved.
- A falling projectile (gel, glob, flak slug, grenade) gains speed at half
  the zone's gravity before each tick's move. Recorded 2026-11-12: 475 a
  second², not 950. One that does not bounce (the flak slug) gains the
  other half after the move (`gravity-after`): recorded 950.
- One without `gravity-after` that turns over in a tick, rising faster
  than 7.05 at its start and falling faster than 7.05 at its end, keeps its
  height until the top of its arc and falls only for the rest of the tick.
  Recorded 2026-11-16 at 30 frames a second: flak chunks, grenades and gel
  follow it with both speeds past 7.13, and the plain move with either
  under 6.97.
- A falling projectile moves a tick longer than 0.05 in steps: 0.05 at a
  time while more than 0.1 is left, then the rest in two halves, each
  step gaining its own gravity before its move. Recorded 2026-11-16: a
  gel over a 0.157 tick at 30 frames a second.
- A shot strikes a surface up to 2 past the end of its move, along its
  path. Recorded 2026-11-13: a flak chunk turned off a floor its move
  ended 1.4 above; INV-6's replay fails fewer checks at 2 than at 2.5.
- A shot stops 2.5 short of a surface it strikes, along its path.
  Recorded 2026-11-12: flak chunks at 30, 85 and 120 frames a second,
  and the blast of a rocket fired at the floor.
- A bounce ends one move and starts another in the same tick: the shot
  falls and moves for the time left. Recorded.
- A shot's hit on a body is moved its hit inset on along the shot, less
  a thousandth of the trace from where its last tick began
  (`UPrimitive::LineCheck`). The inset is 0.4 of the body's radius on a
  dummy or a monster (Engine `Pawn.AdjustHitLocation`), and 0.5 on a
  player or a bot (`PlayerPawn`'s and Botpack `Bot`'s). Recorded: the
  flak slug's and the rocket's push on a dummy, 2026-11-16; a rocket's
  on the player, 2026-11-22 (`UTA-0498`).
- A body that moves onto a shot is met along the shot's last move, from
  where its last tick began, into the body where it now stands, and moved
  in as above. A last move that starts inside the body meets its side,
  towards the shot, unmoved (Engine `Projectile.Touch`). Recorded
  2026-11-14: rockets meeting a thrown target at 120 frames a second.
- A flak slug's chunks start 10 off what it struck, from where its move
  ended, and fly along the slug's own aim, each turned by its own draws
  (Botpack `flakslug.Explode`). Off a body, the direction is from the
  body's centre to the hit. Recorded.
- A shot launched inside a body meets it only if its first move, seen
  from above, heads in towards the body's axis. It meets it where it
  starts, moved in as above. Heading out, it flies on. Recorded
  2026-11-15: a flak slug's chunks started inside the target at 85 frames
  a second; the two heading in hit it, the three heading out flew on.

**Where a shot starts** (Engine `Weapon.ProjectileFire`,
`Weapon.TraceFire`, `Inventory.CalcDrawOffset`):

- From the body's centre, plus the eye height, plus the weapon's view
  offset and `FireOffset`, both turned by the aim. Each weapon's
  numbers are its defaults. Recorded for the rocket: 16 above the
  centre, not 27.
- An instant hit leaves out `FireOffset`'s forward part (Shock, Minigun,
  hammer, chainsaw); the Enforcer scales `FireOffset` by 0.35; the sniper
  starts at the eye.

**Per weapon** (each class's fire functions and states):

- **Refire** ends with the firing animation, at the rate each class
  passes. The script does not hold animation lengths, so the runs
  measure refire. Recorded at 30 and 85 fps, 2026-11-12: each interval
  agrees within one tick, so refire does not move with frame rate. The
  exception is the Minigun's spun-up alt: 0.074 s at 30, 0.078 s at 85.
  A hold's first interval can be longer, by `refire-lead`. Recorded
  2026-11-12 at 30, 85 and 120 fps: the Ripper's primary, 0.404 to
  0.409 s against 0.384 s. The script does not say why. Recorded
  2026-11-13: the Bio Rifle's primary, 0.307 to 0.331 s against 0.286 s.
- **Wind-up:** a press at idle on a mode with `wind-up` fires that long
  after, held or not, and spends `press-ammo` at once with no shot. The
  Enforcer's alt turns the gun first (`Enforcer.AltFiring`; recorded
  0.185 s at 30, 85 and 120 fps, a tap too). The Minigun's press uses a
  round and its first bullet follows a 0.13 s sleep (`Minigun2.Fire`,
  `NormalFire`, `AltFiring`; recorded). The other trigger, down as a
  refire ends, winds up the same way from that moment, and the same
  trigger fires on without (`TournamentWeapon.Finish`,
  `Enforcer.AltFiring`; read from the scripts, UTA-0705). A round the second gun spends
  meanwhile is gone: the wind-up then ends with no shot. Only an
  instant-hit, projectile or melee mode without a charge may have one;
  a charge is refused on a throw, a teleport and a guided mode, and any
  ammo on a throw or a teleport.
- **Hammer:** charge grows 0.75 a second, capped at 1.5. On release it
  traces 120: a body within 90 takes 60 × charge and 66000 × charge;
  the level costs the firer 36 and pushes back 69000 × charge, with
  charge at least 1. Held past a charge of 1, a body 25 ahead fires it;
  the level never does. Recorded. Alt traces 180, scaled by distance ÷ 180: 20 and
  30000 to a body, 24 and 40000 to the firer off the level. Recorded:
  1.01 s of charge gave 45. The alt also turns shots aside
  (`ImpactHammer.TraceAltFire`): each in flight within 550 of the
  firer's centre, in sight, whose direction from the centre has a cosine
  above 0.9 with the aim, gains 750 less its distance along the firer's
  right, to the side it already heads, and keeps its speed. A stuck shot
  is left. Recorded 2026-11-22: a rocket straight ahead turned, one with
  the aim 30 degrees up did not.
- **Chainsaw:** one trace every 0.30 s while held, 20 damage, momentum
  15000 towards the firer. Alt is one slash, 110 damage and 10000,
  landing 0.3 s after the press. Recorded.
- **Enforcer:** 17 damage, momentum 3000; one hit in five, momentum
  15000. A second one picked up doubles it (`Enforcer.HandlePickupQuery`):
  the second gun fires 0.2 s after the first's shot, or after its alt's
  press, from the other side, and then keeps its own cadence while that
  trigger is held (`Weapon.Idle` fires again at once). Both guns share the
  ammo, and both take accuracy 3 × theirs, from 0.75 to 3
  (`Enforcer.TraceFire`): 390 angle units for the primary, and 624
  growing 780 a shot to 1553 for the alt. Recorded 2026-11-22: the second
  gun's first shot 0.2 s after the first's, then every 0.39 s, about
  0.185 s after it. Alt fires repeatedly; its accuracy is 0.4 on the first shot
  and grows 0.5 a shot to 3.4, starting again at each press. Accuracy
  `a` scatters the aim up to `a` × 500 at 10000: in angle units 208,
  then 260 a shot, at most 1756 (`spread-grow`, `spread-max`).
- **Shock:** 40 damage, 60000. A hit on a ball spends 2 ammo more and sets off
  the combo: 165 damage, radius 250, momentum 140000. Recorded: 40.
- **Pulse:** primary every 0.18 s, its start circling the muzzle. Alt
  spends 1 ammo every 0.24 s; the beam reaches 810 in 81-unit pieces.
- **Minigun:** damage 9 to 14 at random; momentum zero, or one hit in
  five a push. Recorded: 9 to 14. Both modes wind up 0.13 s. A held
  primary fires every 0.13 s and presses again every 0.424 s
  (`repress`): a round with no bullet, and a new wind-up
  (`Minigun2.NormalFire`'s `AnimEnd`). A held alt fires every 0.13 s
  (`spin-refire`) until it has been held 0.5 s (`spin-up`), and every
  0.08 s from the shot after. Recorded at 30, 85 and 120 frames a
  second. The original's `Sleep` ends at the tick nearest its time, so
  its cadence moves with the frame rate: 0.147 and 0.073 s at 30. Ours
  does not (INV-5); INV-6's replay rounds these times to each run's
  ticks.
- **Flak:** eight chunks, each from its own place beside the start, right
  and up: (0, 0), (0, -1), (2, 1), (-1, 0), (2, -1), (0, 0), (1, -1),
  (2, 1) (Botpack `UT_FlakCannon.Fire`; rule `flak-spread`). Each is turned up to ±1000 and
  its speed ±100 at random. Alt tosses a slug with lift 200. The slug's
  five chunks keep its aim, not the surface's normal. A chunk bounces
  without limit, keeping 0.8 of its speed along the surface and a random
  0 to 0.64 off it. It flies straight until its first bounce and falls
  at half the zone's gravity after (`bounce-gravity`). In that first
  bounce's tick it falls for the time left and moves for that and a
  whole tick more. Recorded at 30, 85 and 120 frames a second. At most
  three bounces a tick: recorded, a chunk jammed in a corner.
- **Rockets:** the press loads one and spends a round; each 0.88 s held
  loads one more and spends a round, up to six, and the sixth fires them.
  Recorded. Several leave from a circle (radius 4; grenades 7) shifted
  7.5 right and 7 down, at angles 1.0484 rad apart, each up to 4 back at
  random. Rockets fan in yaw: the second and third 600 a radian of their
  angle to the left, the fifth and sixth `(angle − 3) × 600` to the right,
  the fourth along the aim; each after the first × 0.9 to 1.1 in speed.
  Several grenades are each turned up to ±750 in pitch, yaw and roll. A
  rocket gains speed by 50 a second²; a grenade's speed, fuse and bounce
  are part random.
  **Lock-on** (`UT_Eightball`'s Idle state): while idle, the launcher
  looks for a target on going idle and then every 1.25 s, the time past
  each look carried to the next (recorded). A look picks the live body
  nearest the aim from the shot's start, with a cosine above 0.93, nearer
  than 2000 and in sight of the eye (`Pawn.PickTarget`; the 2000 is
  unconfirmed, the function being native). The same body twice running is
  locked on. Each rocket loaded, and the firing, look again and drop a
  lock that finds another; the grenades drop it. Locked, every rocket is a
  seeking one (`UT_SeekingRocket`, 10 s of life): every 0.1 s of flight,
  where its body lies ahead of the way it first flew, it turns half its
  speed's worth towards it, keeping its speed, and accelerates at 25 along
  its new heading. Recorded 2026-11-22: locked 1.25 s after going idle; a
  rocket fired 14 degrees off a body turned at its third tick and struck
  it; one fired before the lock flew straight. A body the level hides is
  never locked (recorded: at 1000 ahead on DM-Deck16][, none was).
- **Bio:** a gel is tossed with lift 120 and bursts after its fuse or on
  a body. In flight it bursts 3.1 to 3.3 s after launch (a 3 s timer,
  then `Exploding`'s 0.1 + FRand() × 0.2); landed, 3.8 s after landing.
  The alt charge steps once its hold passes 0.5 s, spending a round and
  adding that hold, until it reaches 4.1. Recorded. The glob's scale is
  1 + 0.8 × charge, and a gel's is 2. The scale multiplies damage,
  momentum and splash radius (75 × scale, at most 250).
- **Sniper:** a hit above 0.62 of the body's half-height is a head: 100
  and 35000; elsewhere 45 and 30000. Alt zooms (§ 3 item 7).

**Explosions** (Engine `Actor.HurtRadius`): damage and momentum fall off
linearly from the victim's edge, not its centre. A blast meets a victim
whose own radius comes within the blast's, and only in sight of its centre
(`VisibleCollidingActors`, its `bAddOtherRadius` set): never through a
wall.

### 4.10 The Translocator (UTA-0466)

Read from `Translocator` and `TranslocatorTarget`, 2026-11-23, and
recorded at 30, 85 and 120 fps (`tl-` runs in `weapons.txt`). It is slot
1 (Engine `Weapon.InventoryGroup`) and has no ammo. Two archetypes, one
strike and three weapon-file keys carry it:

- **`throw`**, the primary, throws one disc, a projectile kind. The
  disc's direction is the aim with its upward part raised by `lift-share`
  (0.35) of what it lacks of straight up, then made unit length; its speed
  is the kind's 830. It starts at the eye plus the weapon's view offset
  only: `ThrowTarget` adds `FireOffset` along axes it has not yet set, so
  that part is zero (recorded). With a disc out, a press recalls it once it
  has flown more than `recall-after` (0.8 s). A throw waits until
  `rethrow` (0.5 s) has passed since the last throw's time plus
  `throw-wait` (0.1 s), or since the last recall.
- **`teleport`**, the alt, moves the thrower to its disc (a throwing
  weapon's alt is a teleport or nothing): to the disc's
  centre, or `land-up` (40) above it once it rests. The thrower then falls,
  its horizontal speed zeroed and its vertical speed kept. Every other
  live body its cylinder then overlaps dies (Engine `Pawn.EncroachedBy`,
  recorded). Where the body does not fit there, or the level blocks the
  line from its new centre to the disc, it stays where it was. Either way
  the disc is gone. Recorded: landed, mid-flight, and onto a body.
- **The check.** Both modes share one wait, `NormalFire`'s `Sleep(0.1)`:
  after any press it handles, the weapon looks at the triggers again
  `refire` (0.1 s) later, counted from the next tick, with no time
  carried over. A held trigger acts at each look, fire before alt fire.
  Recorded: a held primary throws, recalls and throws again on these
  looks at all three rates.
- **`both-back = yes`**, a weapon key: both triggers held at a look send
  the weapon down and bring back the weapon in hand before it came up.
  Recorded at 30 fps.
- **`strike = settle`**, a projectile kind: it bounces, keeping
  `bounce-keep` (0.3) of its speed along a surface and `bounce-off` (0.3)
  off it, until it has struck a surface facing up (normal's upward part
  over 0.7). Its next strike on such a surface stops it there, at rest;
  off a wall it slides on without bouncing (unrecorded). It stops short
  of a surface by a tenth of its move and 1.5 along its path: recorded,
  the original's floor strikes lie a tenth of the move back at 30, 85
  and 120 fps, and the 1.5 is fitted over the `tl-` runs. A flying
  disc that meets a body other than its thrower stops over that body's
  axis at its own height and falls on through it (`Touch`, recorded). Its
  cylinder is `radius` 10 by `height` 3, a new kind key.
- **Taking it back.** A resting disc its thrower's body moves onto, not
  one the body already overlaps, is taken back (recorded).
- **Disruption** (script only, unrecorded): instant hits and splashes
  meet a disc as they meet a body. Each hit's damage, unscaled, adds to
  its disruption, and knocks it into flight at momentum ÷ `mass` (50), its
  upward speed at least 0.7 of that. Past `disrupt` (65), a teleport to
  it or a recall of it kills its thrower. A projectile's direct strike on
  a disc is not modelled; its splash is.

### 4.11 The Redeemer (UTA-0465)

Read from `WarheadLauncher`, `WarShell`, `GuidedWarshell` and `ShockWave`,
2026-11-23, and recorded at 30, 85 and 120 fps (`rd-` runs in
`weapons.txt`). It is slot 0 (`InventoryGroup` 10) and holds 2, a pickup
giving 1.

- **The primary** is a projectile mode: a shell at 600, speeding up 50 a
  second along its aim to 2000, that explodes on any surface or body but
  its firer's.
- **`guide`**, the alt, launches a shell the firer then steers
  (`GuidedWarshell.MoveRocket`). Each tick, before it moves, its
  velocity gains the steering direction × `steer` (1500) × the tick, and
  is then set to `steer-speed` (550) along the sum. The steering direction
  starts as the aim and follows each tick's change of the firer's aim, its
  pitch freely, its yaw only while that leaves it within `steer-lead`
  (16384) of the shell's own heading. A press of either trigger once
  `arm` (1 s) has passed since the launch blows the shell up where it is.
  The shell also blows up as its firer dies. The weapon then waits
  `recover` (1.3 s) after the shell is gone, however it went, before it
  fires again (`Finishing`). While a shell is steered or the weapon
  recovers, a switch asked for is dropped: the original's `PutDown` sets
  a flag only `Finish` reads, and these states never call it.
- **The blast** is the kind's splash, then a **wave**
  (`wave = redeemer-wave`), started `wave-off` (16) off what the shell
  struck. A wave lasts `lifetime` (1.5 s). Its timer counts every tick
  from the one it starts in and acts each time it passes `every`
  (0.1 s), keeping what is over. An act reaches `scale` × (`grow` × age +
  `start` ÷ (left ÷ lifetime + `edge`)) (`ShockWave.Timer`), the age and
  life left being those before the act's tick; the wave ends after the
  tick its life runs out in. Each act meets every body and shot in sight
  of its centre whose own radius comes within that reach. One farther out
  than the last act's reach, or moving towards the centre, takes damage
  `max(0, damage − falloff × distance)` (1100, 1.1); its velocity gains
  that plus `push` (20) along its direction from the centre with `lift`
  (0.3) added upward, unnormalised, and the hit's momentum is `momentum`
  (1000) along the same. Recorded: the act ticks, the own radius and the
  age before the tick are each what the `rd-` runs' hits need (`rd-near`,
  `rd-fire-up`).
- **A wide shell striking a body** blasts where a line, not its cylinder,
  from where its move began to where it ended meets the body's own
  cylinder; a line that misses blasts on the body's side facing the shell
  (`Projectile.Touch`). This holds for every kind with a radius; recorded
  on the Redeemer, whose 15-wide shell otherwise blasts 15 out.
- **Shot down.** An instant hit, splash or wave act doing more than
  `shot-down` (5) to a shell bursts it: the kind's damage as a splash of
  `shot-down-radius` (350) where it was hit, with no wave
  (`WarShell.TakeDamage`).
- **The view.** While a body steers a shell, `ut-ants` draws from the
  shell, turned by its heading and the roll `MoveRocket` gives it, and
  puts the aim back as it was at the launch when the shell is gone.

## 5. Invariants

- **INV-1** — A set file is strict. An unknown key, an unknown section,
  a repeated key, a missing required key, an out-of-range value, a key
  of another archetype, a reference to a missing name, and § 4's
  cross-key rules (a split chain that comes back round,
  `shot-down-radius` beside `combo`, a throwing weapon's alt other
  than a teleport) are each refused with `MalformedData` naming the line.
  *Test:* `WeaponSetTest.cpp`, one case per refusal.
  *Breaks when:* the parser skips what it does not know.

- **INV-2** — `parse(write(s))` equals `s` for every parsed set,
  the shipped stock set included.
  *Test:* `WeaponSetTest.cpp`.
  *Breaks when:* `write` drops or reorders a key, or rounds a decimal.

- **INV-3** — The shipped stock set parses, and each of § 3 item 2's
  eleven classes maps to exactly one weapon.
  *Test:* `WeaponSetTest.cpp`, reading `ugame::shippedDirectory()`.
  *Breaks when:* a weapon is missing, doubled, or names a missing
  projectile.

- **INV-4** — Behaviour comes from the file. A set differing from the
  stock set in one mode's damage, refire or projectile speed changes
  that result, and only that, in a scripted tick.
  *Test:* `GameTest.cpp`, the stock set against an edited copy.
  *Breaks when:* a number is fixed in code rather than read.

- **INV-5** — The tick is deterministic. A fixed script firing every
  mode, with spread, gives bit-identical game states across runs, across
  the frame mixes of UTA-0017's INV-1, and across GCC, Clang and MSVC.
  The cross-compiler leg hashes the state's integers and the bits of
  its doubles, with no `std::sin` among the inputs.
  *Test:* `GameTest.cpp` on GitHub's matrix.
  *Breaks when:* a draw uses an unseeded or global generator, or the
  platform maths library.

- **INV-6** — The stock set matches the original. Replaying each
  weapon run of § 4.7, each from its recorded start: shots land on the
  same ticks, give or take one; projectiles stay within 1 unit of the
  recording; damage taken is equal; and a body's velocity after a push,
  the hammer and rocket jumps included, is within 1 unit/s. Where the
  original draws at random (§ 3 item 6), the recorded value lies within
  the range our rule draws from, and the rest of the shot matches as
  above. A split's pieces that hit in the tick they are born are never
  logged, so the replay draws that tick again until as many hit as the
  original's. A launch a tick out flies frames of other lengths and
  reaches a body over other ticks, so its hits on a body are compared as
  one: damage summed, and the velocity after the last less the fall
  between the first and the last. A teleport lands within 1 unit of where
  the original's player is logged, and a telefrag kills on the same tick,
  give or take one (UTA-0466). A run at a missed frame rate pairs its
  shots by order of launch, not by tick (§ 4.7). Five differences are allowed (user, 2026-11-13,
  2026-11-15, for the Enforcer's primary 2026-11-22, and for the Redeemer's wave 2026-11-23):
  a blast at the firer's own feet may differ by 3 damage and 25 unit/s,
  because the original's player hovers 4.8 units over the floor and ours
  does not; a mode whose original sleeps between shots (the Minigun's two,
  the Enforcer's two, the Pulse Gun's and the Chainsaw's primary) may
  fire one shot more or fewer in a run, each within three ticks, because
  our cadence does not move with the frame rate as the original's does;
  a stuck shot may rest within 3 units; and a body that moves onto a
  shot keeps the push, where the original logs it and then drops it, so
  that hit's velocity is compared with the logged push within a tick's
  gravity; and in a run where a Redeemer's wave may hit (§ 4.11), each
  hit's damage is within 12 and its push within 8 unit/s, a push on a
  body that landed or was pressed against a wall in that frame is not
  compared, and a run at a missed rate may count one hit more or fewer,
  because the original hovers and keeps a falling body's speed into a
  wall (UTA-0506).
  *Test:* `RealWeaponTest.cpp`, label `real`, which prints each run's
  worst error.
  *Breaks when:* a measured number or an archetype's rule is wrong.

- **INV-7** — Ammo is never spent below zero. A mode with less ammo than
  its `ammo` fires nothing and changes nothing.
  *Test:* `GameTest.cpp`.
  *Breaks when:* the check follows the spend.

- **INV-8** — A combo needs a hit. An instant hit that enters a shock
  ball's radius sets off its combo and removes the ball; one passing
  outside it, by any margin, does not.
  *Test:* `GameTest.cpp`, a ball and two shots on a hand-built level.
  *Breaks when:* the test uses the ball's centre or ignores its radius.

- **INV-9** — A body is hit where its cylinder is. A segment passing
  at `radius − 0.01` from the axis hits; at `radius + 0.01` it misses;
  above or below the cylinder it misses.
  *Test:* `GameTest.cpp`.
  *Breaks when:* bodies are tested as spheres or boxes.

## 6. Failure modes

- No stock set at `shippedDirectory()`, or a `--weapons` file that
  does not exist or does not parse: `ut-ants` refuses to start the
  walking mode and says which file and line.
- The install or the recordings missing: `RealWeaponTest` fails, naming
  what it lacks; it never skips.
- A projectile spawning inside solid strikes at once, where it is.
- A body inside solid when pushed keeps UTA-0017's rule: it does not
  move that tick.

## 7. Tests

`IniTextTest.cpp` for the moved reader; the recipe's existing tests
unchanged. UTA-0466's rules (§ 4.10) and UTA-0465's (§ 4.11) are
`GameTest.cpp` and `WeaponSetTest.cpp` cases by their ids; the view from
a steered shell is a `ClientWeaponsTest.cpp` case. INV-1, INV-2 and INV-3 in `WeaponSetTest.cpp`. INV-4,
INV-5, INV-7, INV-8 and INV-9 in `GameTest.cpp`, on hand-built levels;
UTA-0468's rules there too, by its id. INV-6 in
`RealWeaponTest.cpp`, label `real`, reading the recordings
`UTA_WEAPON_RECORDINGS` names, as `RealMovementTest.cpp` does. A
`scripts/mutations/` file for `ugame` covers INV-4, INV-7, INV-8 and
INV-9.

## 8. Alternatives considered (and rejected)

- **Weapons as code, one class each.** A super-weapon set would then
  be a second codebase, which `docs/design.md` rules out.
- **A TOML or JSON file with a library.** A new dependency, and a
  second format beside the recipe's for the same audience.
- **Reading numbers from each player's `Botpack.u`.** The user chose
  one shared table (§ 3 item 4). A modified install would change play,
  and much of a weapon is script that is never read.
- **Numbers compiled in for now.** Rejected by the user: a set would
  need a rebuild, and the format would still be owed to UTA-0029.
- **Hitboxes rather than cylinders.** Not how the original hits, and
  **S2** asks for the original's feel.

## 9. Out of scope

The Redeemer's red tint, static and target marks on the view, and its
smoke. Projectiles touching other projectiles. The Translocator's team rules (no team play
yet) and the bot's use of it (UTA-0025). Weapon models, hand
animation and muzzle flashes (UTA-0467). Sounds are
`docs/specs/UTA-0467-weapon-sounds.md`: its § 4.2 adds the sound keys to
this file's format, and its § 4.3 adds `Game::cues` beside the events.
Placed weapon and ammo pickups (UTA-0027). The launcher's tight wad, its
alt held while loading.
Choosing a set per map (UTA-0029). The weapon wheel (UTA-0020).
Sending a set to a joining player (with networking). Armour.

## 10. What checks this

| Invariant | Checked by |
|---|---|
| INV-1, INV-2, INV-3 | `WeaponSetTest` |
| INV-4, INV-7, INV-8, INV-9 | `GameTest`, and the `ugame` mutation file |
| INV-5 | `GameTest` on GitHub's matrix |
| INV-6 | `RealWeaponTest`, run by hand: nothing runs the real tier automatically |
| § 4.3, the recipe reads as before | the recipe's existing tests |
| § 4.8, firing feels like UT99 | The user, playing it |

## 11. Cross-doc impact

- UTA-0017's spec § 4.2: `MoveCommand` gains aim and buttons (§ 4.6).
- UTA-0113's spec § 4.2: its line reader lives in `core::IniText`.
- `docs/design.md` § The parts: `ugame` exists; `weapons/` ships beside
  `recipes/`.
- UTA-0020: the wheel shows the inventory § 4.5 holds.
- UTA-0029: a per-map weapon set is a file in § 4.2's format.
- ADR-0004: a weapon class resolves through `class` (§ 4.2).

## 12. Cold-eyes loop log

No review: the gate is cancelled here (`CLAUDE.md` § Contract
reviews). Building it is the reviewer. Record:
`docs/reviews/UTA-0019-weapon-set-loop-log.md`.

## 13. Resource cost

A shot is one segment test, or a few projectiles each swept once a
tick. Unmeasured until built; `GameTest` prints a busy tick's time.

## 14. Open questions

None. Whether refire moves with frame rate is answered in § 4.9,
**Refire**.
