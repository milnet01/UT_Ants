# UTA-0121 — `ut-paths`: propose bot path nodes for UT99's maps

**Status:** accepted (2026-09-12), at the review's cap; amended for UTA-0125
(§ 3 decision 10, INV-11) and accepted again (2026-09-11), at that review's
cap. Amended for UTA-0133 and accepted again (2026-09-12), at that review's
cap — § 4.7's Search rule now keys the fallback goal on a navigation point
that touches the exit, with INV-13 added, INV-12's fixture gaining a `sceneOf`
leg, and INV-7 gaining the half of the substitution rule nothing tested. The
amendment needs no change to INV-7's own fixture; the gap INV-7 now names
does. The gate ran before its code, per CLAUDE.md rule 14, and the code
has since shipped. The measurements behind it are on ROADMAP UTA-0133.
Amended for UTA-0139 (2026-09-14): each exit's `noRoute` word (§ 4.3, § 4.6's
teleporters, § 4.7's Why no route, INV-14), and accepted again (2026-09-14),
converged on the review's second loop; its code has since shipped. The measurements behind it are on ROADMAP UTA-0139.
Amended for UTA-0140 (2026-09-14): § 4.5's columns stop at the world bound
and the walk graph indexes the laid columns alone, with INV-15 added; INV-7
now names § 4.7's last resort. Accepted again (2026-09-14), at the review's
cap. Its code is built (UTA-0140). The measurements behind it are on
ROADMAP UTA-0140.
Amended for UTA-0142 (2026-09-25): § 3 decision 10 drops a special link
leaving a teleporter that starts switched off and that nothing switches on,
with INV-16 added. The census behind it is on ROADMAP UTA-0142.
Amended for UTA-0267 (2026-10-01): § 4.7's hops and search keep off a slope
too steep to stand on, with INV-5 gaining a bank. The lattice build behind it
is on ROADMAP UTA-0267.
Amended for UTA-0266 (2026-10-01): § 3 decision 10 drops pruned specs, with
INV-11 gaining a pruned one. The count behind it is on ROADMAP UTA-0266.
**Kind:** feature.
**Source:** ROADMAP UTA-0121 (user-request-2026-09-11).

**Blocked by:** UTA-0111, shipped.
**Pairs with:** UT_MonsterHunt's GAME-0095, which applies the output.

**Layman:** A tool that works out where extra breadcrumbs belong in old maps,
so UT99's own bots can find their way to the exit.

## 1. Goal

A command, `ut-paths`, reads a map from the install and writes one JSON file
proposing PathNode positions. Each position is where a player can stand. The
nodes run from the part of the map's path network its start can reach toward
each exit: to the exit itself, or on a `PARTITIONED` map to the part of the
network that reaches a navigation point touching the exit (§ 4.7).
UT_MonsterHunt adds them to its path-building recipe, and UT's editor links
them.

## 2. Problem

1. **UT_MonsterHunt's route census finds maps whose exit no bot reaches.**
   Two of its groups are path problems (their `docs/route-census-split.md`).
   `EXIT_OFF_NET`: the exit is far from every navigation point.
   `PARTITIONED`: a navigation point is near the exit, but the start's part
   of the network never reaches it. Their split script,
   `analysis/routecensus_split.py`, separates the two at the furthest
   exit-to-node distance seen on any map that routed.
2. **Their recipe places seeds without checking them.**
   `analysis/seedpaths.py` writes each seed's `Location` verbatim, with no
   floor snap and no collision check. So a proposed position must already be
   one a player can stand at.
3. **Nothing here knows where a player can stand.** `unav::NavGraph` holds
   nodes and reach specs but no positions (`src/unav/Graphs.h`).
   `ubundle::CollisionTree` answers whether a point is solid (UTA-0111 § 4.5),
   and nothing yet traces a segment, finds a floor or tests a body.
4. **The agreed hand-off needs an MD5**, and only SHA-256 exists
   (`src/core/Sha256.h`).
5. **This is the third tool writing JSON by hand.** `tools/ut-bake/Cli.cpp`'s
   string escaper is a copy of `tools/ut-dump/main.cpp`'s, and says a third
   is the point to share it.

## 3. Scope decisions (agreed with the user)

The user decided three things (ROADMAP UTA-0121, 2026-09-11):

1. **This project writes no UT99 map file.** It proposes positions, and
   UT_MonsterHunt applies them.
2. **The format is agreed with UT_MonsterHunt (their GAME-0095):** one JSON
   file per map holding `map`, `md5`, `group`, `exits` and `nodes`, every
   MonsterEnd in `exits`, positions in world units on UT's axes, and Z where
   UT stores a standing actor. A map whose only walkable connection crosses a
   mover's brush is flagged, not counted as a failure.
3. **Lifts, teleporters, doors opened by shooting, and their
   `PAWN_ANCHORED_NO_ROUTE` group are out of reach.**

The choices below are mine, the user being away and having left them to me.

4. **The body is the census surveyor's.** `Botpack.TMale1`, which their probe
   spawns, resolves to CollisionRadius 17, CollisionHeight 39 and
   MaxStepHeight 25 (§ 13's probe, over the install's own packages). A node
   stands with its Location 39 above the floor, the middle of that cylinder.
   What size UT's editor tests a seed at is § 14's open question.
5. **Walking is modelled conservatively.** A player steps up or down at most
   25 between neighbouring spots, or walks one ramp. Jumps and drops are not
   modelled, so a route needing one is not found. Anything this finds, a bot
   can walk.
6. **A floor is a surface whose normal's Z is at least 0.7.** That is not UT's
   measured limit, which no source here states; it is the value
   UT_MonsterHunt's own wall heuristic uses (their `analysis/wallcheck.py`).
   The real-asset case prints the floor under every shipped PlayerStart and
   PathNode, which is what would show it too strict.
7. **Movers block first.** A route is searched with every mover's box solid.
   Only where none is found is it searched again with them open; a route found
   then is the mover flag.
8. **Nodes are spaced for UT's linker.** Each straight hop between proposed
   nodes is clear and at most 350 long, and none is within 50 of another
   navigation point unless the path leaves no other choice. UnrealWiki's Basic Bot Pathing: "A distance of 300 to
   700 UUs seems to work well", "No farther then 300 to 350 on steps and
   ramps", and closer than 50 "UnrealEd will notify you that your paths are
   too close together". One cap of 350 meets both distances without telling
   a ramp from a floor. UT's own link limit is not stated in any source
   reached here.
   Source: <https://beyondunrealwiki.github.io/pages/basic-bot-pathing.html>.
9. **The code lives in the tool**, not in a library. `uworld` does not exist,
   and UTA-0017 owns real body-against-level collision. A second user moves
   this code (§ 8).
10. **The network is followed only over the edges a walking bot may use**
    (UTA-0125, 2026-09-11). UT decides that with `FReachSpec::supports`: the
    spec's `CollisionRadius` and `CollisionHeight` at least the pawn's, and
    every one of its `reachFlags` among the pawn's movement flags
    (`Engine/Inc/UnReach.h`). `APawn::calcMoveFlags` builds those flags from
    the pawn's abilities (`Engine/Inc/APawn.h`, whose `EReachSpecFlags` gives
    `R_WALK` 1, `R_FLY` 2, `R_SWIM` 4, `R_JUMP` 8, `R_DOOR` 16, `R_SPECIAL`
    32 and `R_PLAYERONLY` 64). `Bot.PreSetMovement` gives `Botpack.Bot`
    walking, swimming, jumping, doors and special moves, and its `bIsPlayer`
    is true, so the walking bot here moves by every flag but `R_FLY`, at
    § 3 decision 4's body. UT_MonsterHunt found this testing the first
    build: on MH-AD_Concrete_and_floors_v3 the start's part reached the
    exit only over flying specs, so nodes chained from it helped no bot.
    Source: <https://github.com/stephank/surreal> (UT 4.32's public
    headers) and <https://github.com/Slipyx/UT99> (`Botpack/Bot.uc`).

    **A pruned spec is never followed** (UTA-0266). A spec's pruned byte
    marks one the path builder moved to `prunedPaths`. UT_MonsterHunt's
    spec probe walks `Paths` alone, and its reach agrees with the census on
    every ROUTE map it was checked against. A pruned spec's ends are joined
    by another route, which may need a move the bot lacks. Measured
    2026-10-01 over the 861 maps ut-paths wrote: on 38, a pruned walking
    spec has no walking replacement among the kept specs. So the network
    drops every spec whose pruned byte is set.

    **A teleporter nothing switches on is a dead end** (UTA-0142,
    2026-09-25). `Teleporter.Touch` sends nobody on while the touched
    teleporter's `bEnabled` is false, and `Teleporter.Trigger` flips
    `bEnabled`. So the network drops an `R_SPECIAL` edge that LEAVES a
    teleporter when both hold:
    - its resolved `bEnabled` is false;
    - no other actor's event names its resolved `Tag`.
    An event names a tag when the actor's resolved `Event`, `BumpEvent`,
    `PlayerBumpEvent` or `FirstHatePlayerEvent`, or any element of its
    `OutEvents`, equals the tag, case-folded.
    Three cases keep their edges:
    - an edge arriving at such a teleporter, because `Touch` checks only
      the teleporter touched;
    - a teleporter that starts switched off and that some event names.
      The engine's own planner routes through one at round start
      (UT_MonsterHunt's GAME-0120, on MH-BunchOfHPSBFix);
    - a teleporter with no resolved `Tag`, or an empty one.
    Source: UT 469e's `Engine/Classes/Teleporter.uc` (`Touch`, `Trigger`,
    `FindTriggerActor`).

## 4. Design

### 4.1 The files

| File | Holds |
|---|---|
| `tools/ut-paths/main.cpp`, `Cli.h`, `Cli.cpp` | the command line (§ 4.2) |
| `tools/ut-paths/Trace.h` | point and segment checks against a tree (§ 4.4), forwarded from `src/uworld/CollisionQuery.h`, where UTA-0112 § 4.10 and then UTA-0158 moved them |
| `tools/ut-paths/Walkable.h`, `Walkable.cpp` | standing spots and the walk graph (§ 4.5) |
| `tools/ut-paths/Seeds.h`, `Seeds.cpp` | the start, exits, network part, routes and nodes (§ 4.6, § 4.7) |
| `tools/ut-paths/Suspects.h`, `Suspects.cpp` | `--suspect-spots`' spots (§ 4.2, UTA-0514) |
| `tools/ut-paths/CMakeLists.txt`, `Library.cmake` | `ut-paths`, and `uta_paths`, the library of all but `main.cpp`, linking `uta_ubake` |
| `tools/common/Json.h` | the shared string escaper (§ 4.8) |
| `src/core/Md5.h`, `Md5.cpp` | RFC 1321 MD5 (§ 4.8) |

`tools/CMakeLists.txt` adds `ut-paths`, and `uta_tools_common`, the
interface library carrying `tools/common/`. `Cli.cpp`, `Walkable.cpp`, `Seeds.cpp` and `Suspects.cpp` are built once into
`uta_paths` (`tools/ut-paths/Library.cmake`, UTA-0433), which the tool and
`uta_unit_tests` link. `src/ubake/Bake.h`
declares the bake's `findLevel` and `findModel` in `detail`, so `sceneOf`
finds a map's Level and Model as a bake does.

### 4.2 The command line

```text
ut-paths --install <dir> --census <tsv> --out <dir> [<map> ...]
ut-paths --install <dir> --out <dir> --map-file <file.unr> --group EXIT_OFF_NET|PARTITIONED
ut-paths --install <dir> --out <dir> --suspect-spots <file.unr> ...
```

- `--census` is UT_MonsterHunt's split TSV. Its header names a `map` and a
  `group` column. Rows whose group is `EXIT_OFF_NET` or `PARTITIONED` are the
  work; every other row is ignored.
- Named maps narrow the work. A named map that is not such a row is refused.
- Each map is read from `<install>/Maps/<map>.unr`, the name as the TSV
  spells it, a `-BP` name included, and writes `<out>/<map>.json` through a
  temporary file and a rename. With no such file, the folder and file are
  matched by folded name, as the resolver matches a package, the first in
  name order winning (UTA-0372). A map with no file there is skipped: named
  in the output, and not a refusal. Its entry adds, when not empty,
  `elsewhere`, files of its name in other folders of the install, and
  `differentNames`, `Maps/` names differing only in punctuation; neither is
  read (UTA-0137). UT_MonsterHunt's GAME-0092 moved some census maps out of
  `Maps/`.
- **Amended by `UTA-0495`.** `--map-file` names one map file, anywhere, a
  staging folder included, and `--group` gives its group; there is no census
  and no named map. Its name is the file's stem, under the same plain-name
  rule, and it writes `<out>/<stem>.json`. A missing file is refused, since
  the caller named it. UT_MonsterHunt passes the group from its own route
  verdict.
- **Added by `UTA-0514`.** `--suspect-spots` takes map files and proposes
  nothing. For each it writes `<out>/<stem>.spots.ini`: the walk graph's
  spots, reached from the start or not, whose eye, 27 above the centre, lies in empty
  render-BSP space with no leaf, one per 256-unit cube, at most 16, as
  `AddSpots=(X=,Y=,Z=)` lines for UT_MonsterHunt's MHUndrawnProbe.
  `UTA-0516` orders them: cubes holding a spot a walk from the start
  reaches come first, shown by that spot, then most suspects first; a
  `; reached N of M` comment line comes before them. Its summary is `<out>/ut-paths-spots.json`.
  **Amended by `UTA-0539`:** a map with no MonsterEnd still gets its spots,
  since a hole needs no exit; a PlayerStart is still needed. Locked by
  `tests/unit/PathSuspectsTest.cpp`.
- Standard output is one JSON object, as ut-bake's is, and the same object is
  written to `<out>/ut-paths-summary.json`, so a reader of the directory sees
  every map the run took, skipped ones included. Standard error is for
  people.

  ```json
  {"schema": 1, "maps": [
    {"map": "MH-A", "status": "written", "exits": 1, "nodes": 7},
    {"map": "MH-B", "status": "skipped", "why": "no file in Maps/"},
    {"map": "MH-C", "status": "refused", "why": "<the refusal's message>"}
  ]}
  ```
- Exit status: 0 when every map was written or skipped, 1 when any was
  refused, the census does not read or the summary is not written, 2 for
  bad arguments (UTA-0224).

### 4.3 The per-map file

```json
{
  "schema": 1,
  "map": "MH-Example",
  "md5": "0123456789abcdef0123456789abcdef",
  "group": "EXIT_OFF_NET",
  "moverOnly": false,
  "exits": [
    {"x": 1024, "y": -512, "z": 96, "route": "found", "offWorld": false, "noRoute": null}
  ],
  "nodes": [
    {"x": 400, "y": -300, "z": 39}
  ]
}
```

- **`md5`** is of the bytes of the `.unr` read, as 32 lower-case hex digits.
- **`group`** is the TSV's.
- **`exits`** holds every actor whose class descends from `MonsterEnd`, in the
  level's actor order, at its resolved `Location` (§ 4.6), written as the
  float it is stored as. `route` is `found`, `mover` or `none` (§ 4.7).
- **`offWorld`** is whether the exit is off the world (§ 4.6), decided on the
  same resolved `Location` written as `x`, `y` and `z` — its own property else
  its class default, never the own property alone. It is independent of
  `route`: the exit is searched like any other and keeps whatever word § 4.7
  gives it, which on an `EXIT_OFF_NET` map is `none` and on a `PARTITIONED`
  map may be `found` or `mover` from the fallback goal. So it is the mark and
  not the route that tells a consumer the exit is off the world. `schema`
  stays 1: a field is added and nothing already written changes meaning.
- **`noRoute`** is written after `offWorld` on every exit. It is `null` unless
  the exit's route is `none`, and then one word from § 4.7's Why no route:
  `startOffGraph`, `exitOffGraph`, `teleporter`, `mover` or `walled`. It names
  what this tool's walk graph meets, not the map's cause. It is independent of
  `offWorld`: an off-world exit whose route is `none` carries both. `schema`
  stays 1, for `offWorld`'s reason.
- **`moverOnly`** is true exactly when no exit's route is `found` and at least
  one is `mover`.
- **`nodes`** are the proposed positions, exit by exit, each exit's in route
  order from the network toward the exit. It is empty when no route is
  `found`.
- **Numbers.** A node's position is computed in double, rounded once to
  `float`, UT's own storage type, and written as that float's shortest
  round-trip decimal (`std::to_chars`). An exit's is its `Location`, already
  a float.

### 4.4 Tracing the tree

```cpp
namespace uta::paths {

/// SS 4.5 of UTA-0111: whether `p` is in empty space.
[[nodiscard]] bool isEmpty(const ubundle::CollisionTree& tree, const Vec3& p);

struct Hit {
    double fraction = 1;  ///< along a to b; 1 when nothing is hit
    Vec3 normal{};        ///< the crossed plane's normal, facing a
};

/// The first point from a to b where empty space turns solid.
[[nodiscard]] Hit trace(const ubundle::CollisionTree& tree, const Vec3& a, const Vec3& b);

/// The first point from a to b where solid turns empty: SS 4.5's floors.
[[nodiscard]] Hit traceOut(const ubundle::CollisionTree& tree, const Vec3& a, const Vec3& b);

}  // namespace uta::paths
```

UTA-0112 § 4.10 has since moved these, with `Vec3`, into `ubake`, and UTA-0158
on into `src/uworld/CollisionQuery.h` in namespace `uta::uworld`, unchanged;
`tools/ut-paths/Trace.h` brings them back into `uta::paths`.

`Vec3` is three doubles. Both functions follow UTA-0111 § 4.5: the walk starts
at node 0 with the tree's `outside`, updates it by `FBspNode::ChildOutside`
with no extra flags, and a point with `normal · p > distance` takes `front`.

`trace` splits the segment at each node's plane it straddles and descends
the near part first, carrying `outside` down each side. A part touching a
plane at one end only goes with its other end: a split's far part starts on
the plane, and where a later node shares it, a coplanar node or two rooms
sharing a face, a split there would be a solid part of no length. The first leaf reached
that is solid ends it. The crossing is on the plane of the node where the
segment was split into empty and solid parts; `normal` is that plane's,
reversed if needed to face `a`. A segment starting in solid returns fraction
0. The walk ends because § 4.2 item 2 of UTA-0111 holds for any tree a bake
wrote.

### 4.5 Where a player can stand

The body is § 3 decision 4's: radius `R` 17, half-height `H` 39, step `S` 25.
A floor needs a normal with Z at least `F`, 0.7 (§ 3 decision 6).

- **Columns.** Over the level tree's points' bounding box, a grid of columns
  32 apart in X and Y. Only the columns whose X and Y both lie within ±32768,
  the world cube § 4.6 describes, are laid; the others are skipped, never
  moved, so each laid column stands where the whole box's grid puts it. The
  walk graph indexes the laid columns alone: `WalkGraph::origin` is the lowest
  laid column's X and Y, and `columns` and `rows` count the laid columns on X
  and on Y. No player stands outside that cube, and some
  maps carry geometry far past it. The box's height is not bounded: a
  column's cost is its floors, which the geometry already bounds.
- **Floors.** In each column, from the box's top down: trace to the first
  solid, keep the hit if its normal's Z is at least `F`, then step 1 below it
  and trace down to where space is empty again, and repeat. Each kept hit at
  height `z` is a candidate spot at `z + H`.
- **Fit.** A spot is kept only if every probe point is empty: the centre, the
  centre raised and lowered by `H - 1`, and eight points on the radius `R`
  circle at each of the heights `-H + S + 1`, `0` and `H - 1` from the centre.
  This is a sampled test, not a swept cylinder (§ 9).
- **Walk graph.** Spots in the eight neighbouring columns join when the three
  segments between them, at the same three heights from each centre, trace
  clear, and either their heights differ by at most `S` or their floors lie
  on one plane: the two floor hits' normals match, and each hit lies within 1
  of the other's plane. That second case is a ramp, since a floor as steep as
  `F` rises about 33 between columns 32 apart. A third case, added by
  `UTA-0123`, is a staircase: the floor straight below the point midway
  between the two centres is walkable (normal Z at least `F`) and within `S`
  of each spot's floor. 16-unit steps on 16-unit treads rise 32 between
  columns, which neither of the first two cases joins.

### 4.6 The start, the exits and the network

- **The start** is the first actor in the level's actor list
  (`upkg::Level::actors`) whose class descends from `Engine.PlayerStart`, as
  UT_MonsterHunt's probe takes it.
- **The exits** are the actors whose class descends from `MonsterEnd`.
  Ancestry comes from `ubake::buildActors`, so an exit is found whatever
  package declares its class. An actor the level names in two slots is one
  exit, as `buildActors` places it once (UTA-0110 § 4.5 step 1, UTA-0124).
- **The teleporters** are the actors whose class descends from
  `Engine.Teleporter`, in the level's actor order, each once, as the exits
  are. Whether one is enabled, and where it leads, is not read.
- **Positions** are each actor's resolved `Location`: its own property, else
  its class default (`ubake::detail::resolvedRecord`).
- **Off the world.** An exit is off the world when any coordinate of its
  resolved `Location` is at least 32767 in magnitude. The threshold rests on
  the measurement, not on a source: every exit measured for this rule sits at
  32768 or one unit inside it, on all three axes at once, which is why the
  test is 32767 and not 32768. UT's world is understood to be the cube from
  -32768 to 32768 per axis, which is where that clustering comes from, but
  this project holds no UT source stating it and the rule does not depend on
  it. It is tested per axis so that a position clamped on one axis alone is
  caught; that case is unmeasured here.
- **The network** is `unav::buildNavGraph`'s graph, keeping only the edges a
  walking bot may use (§ 3 decision 10). Its start part is every node
  reachable, over those edges in their stated direction, from the node
  nearest the start's Location.
- **Placing an actor on the walk graph.** Its spot is the one nearest its
  Location among spots in columns within 64 of it horizontally, whose centre
  is within `H + S` of it vertically. An actor with none is off the graph.
- **Touching an exit.** A spot touches an exit when it lies inside the exit's
  collision cylinder grown by the body: horizontally within the exit's
  resolved `CollisionRadius` plus `R`, vertically within its
  `CollisionHeight` plus `H`. MonsterEnd defaults to 40 and 40.

### 4.7 Routes and nodes

```cpp
namespace uta::paths {

/// UT's CollisionRadius and CollisionHeight, the height a half-height.
struct Cylinder { Vec3 centre{}; double radius = 0, height = 0; };
struct Box { Vec3 min{}, max{}; };

/// One map, read and placed: what SS 4.6 and the movers' boxes produce.
struct Scene {
    ubundle::CollisionTree tree;                             ///< the level's
    std::vector<Vec3> network;                               ///< each navigation point's Location
    std::vector<std::pair<std::size_t, std::size_t>> edges;  ///< into `network`, from then to; SS 3 decision 10's only
    Vec3 start{};
    std::vector<Cylinder> exits;                             ///< Location and collision size
    std::vector<Box> movers;                                 ///< world boxes
    std::vector<Vec3> teleporters;                           ///< each teleporter's Location
};

enum class Route { Found, Mover, None };

/// SS 4.7's Why no route; `Routed` for an exit whose route is not `None`.
enum class NoRoute { Routed, StartOffGraph, ExitOffGraph, Teleporter, Mover, Walled };

struct Proposal {
    std::vector<Route> routes;      ///< one per exit, in `Scene::exits` order
    std::vector<Vec3> nodes;
    std::vector<NoRoute> noRoutes;  ///< one per exit, in `Scene::exits` order
};

[[nodiscard]] Result<Scene> sceneOf(const upkg::Package& map, std::string_view mapName,
                                    const upkg::PackageResolver& resolver);
/// `partitioned` is whether the map's census group is PARTITIONED (SS 4.7).
[[nodiscard]] Proposal propose(const Scene& scene, bool partitioned);
[[nodiscard]] std::string toJson(std::string_view map, std::string_view md5, std::string_view group,
                                 const Scene& scene, const Proposal& proposal);

}  // namespace uta::paths
```

- **Movers.** Each mover's tree, from `ubake::buildMoverCollision`, is placed
  by UTA-0119 § 4.5's formula with its `MOVR` shape's `location`, `rotation`
  and `postScale`. Its box is the world-axis box around its placed points. A
  spot whose body box overlaps a mover's box is a mover spot.
- **Search.** For each exit: the shortest path, by distance, from the start
  part's placed spots, and the start's own, to a goal spot. A spot touching
  the exit is a goal. On a `PARTITIONED` map, so is a spot placed for a
  navigation point outside the start part from which the network reaches a
  navigation point that **touches** the exit, by the same test a spot does
  (§ 4.6): the chain bridges the gap and stops, because the network finishes
  the route from there. **The fallback is keyed on a navigation point that
  touches the exit, never on the one nearest it.** Those are different tests,
  a distance against § 4.6's cylinder, and they can name different points.
  Where none touches, the network reaches the exit's neighbourhood and not the
  exit: the set is empty, so no fallback goal is offered, however much of the
  network reaches the point nearest the exit, and the chain reaches the exit's
  own spots or the route is not `found`. First with mover spots removed; a path
  found is `found`. Else with them kept; a path found is `mover`. Else `none`.
  Where a `found` path holds a spot a slope lies near (Hops), the search runs
  again with those spots removed too, all but the path's sources and goals;
  a path found replaces the first. The route stays `found` either way.
- **Why no route.** An exit whose route is `found` or `mover` is `Routed`. For
  one whose route is `none`, the first of these that holds names it:
  1. `startOffGraph`: the search has no source, since neither the start nor
     any node of its part is placed on the walk graph.
  2. `exitOffGraph`: the search's goal set is empty: no spot touches the exit,
     and no spot is a fallback goal, even where a navigation point touches it.
  3. `teleporter`: a teleporter is placed (§ 4.6) on a spot in the start's
     region or the exit's region.
  4. `mover`: a mover spot is in either region.
  5. `walled`: none of the above.

  The start's region is every spot reachable from a source over the walk
  graph's joins, mover spots kept. The exit's region is every spot reachable
  the same way from a goal spot, a fallback goal included. A teleporter placed
  on no spot is in neither. The word names what this model meets, not the
  map's cause: a
  teleporter lying between the two regions is in neither, and a staircase the
  walk graph splits (ROADMAP UTA-0123) reads `walled`. `teleporter` comes
  before `mover` because a region holding both is the more specific case.
- **Hops.** A hop from one position to another is allowed when it is at
  most 350 long; at each of § 4.5's three heights, its centre segment and the
  two parallel to it `R` to either side trace clear, so a body does not clip a
  corner the centre misses (ROADMAP UTA-0196); its
  centre segment, grown by `R` across and `H` up and down, meets no mover's
  box; and at every 32 along it, a spot of the walk graph that is not a
  mover spot lies within 32 horizontally and within `S` of the hop's own
  height there. So a hop never spans a pit or a door the path went round.
  And no slope lies near it: no floor too steep to stand on (normal Z under
  0.7) within `R` + 2 horizontally of its centre segment, between its head
  and a step under its floor, read every 2. UT's builder refuses most hops
  passing within `R` + 1 of one and links those keeping further off; the
  extra 1 covers what a read every 2 misses (ROADMAP UTA-0267). A spot a
  slope lies near is one this test fails for a hop of no length at it.
- **Nodes.** Along a `found` path, from its first spot: the next point is the
  furthest spot along the path with an allowed hop from the chain's last
  point. Where that spot lies within 50 of an existing navigation point, or
  of a node already proposed for this map — an earlier exit's chain included,
  the proposal being one list — that point takes its place if the hop to it
  is allowed; if not, the furthest spot with an allowed hop and no such point
  within 50 is taken, and failing that the spot itself. A spot taken is
  proposed as a node, and the next hop is measured from whatever was taken.
  The path's last spot ends the chain, by the same rule.

### 4.8 MD5 and the JSON escaper

```cpp
namespace uta {
/// RFC 1321 MD5, fed in any number of pieces, as Sha256 is.
class Md5 { /* add(std::span<const std::byte>), finish() -> std::array<std::byte, 16> */ };
[[nodiscard]] std::array<std::byte, 16> md5(std::span<const std::byte> bytes);
}
```

`tools/common/Json.h` holds the one string escaper, header-only.
`tools/ut-dump/main.cpp` and `tools/ut-bake/Cli.cpp` drop their copies for it.

## 5. Invariants

- **INV-1** — `md5` returns RFC 1321's digest for every test string in its
  appendix A.5, whole and fed in pieces.
  *Test:* `tests/unit/CoreMd5Test.cpp`: each A.5 string hashed whole, and
  again fed to `Md5` a byte at a time.
  *Breaks when:* a round's shift or constant is wrong, the length is appended
  big-endian, or a piece boundary loses buffered bytes.

- **INV-2** — `trace` returns the first crossing into solid, and its normal
  faces the start.
  *Test:* `tests/unit/PathTraceTest.cpp`: a tree built in memory whose floor
  is `z = 0` and whose slab is solid from `z = 100` to `z = 120`. A segment
  from `z = 200` to `z = -10` hits at the slab's top with normal `+Z`; from
  `z = 50` to `z = -10`, the floor with `+Z`; from `z = 50` upward, the slab's
  underside with `-Z`; one wholly at `z = 50`, nothing.
  *Breaks when:* the far part is descended first, `outside` is not carried
  through a split, or the normal is left facing away.

- **INV-3** — A spot stands `H` above a floor, and only where the body fits
  and the floor is flat enough.
  *Test:* `tests/unit/PathWalkableTest.cpp`: a floor at `z = 0` under a
  ceiling at `z = 100` gives spots at exactly `z = 39`; under a ceiling at
  `z = 70` it gives none; a floor tilted to normal Z 0.6 gives none, and one
  at 0.8 gives spots.
  *Breaks when:* the spot sits on the floor, the fit ignores the ceiling, or
  the slope test is reversed.

- **INV-4** — Spots join only within a step, along one ramp, or up a
  staircase whose midway floor is within a step of each, and with the way
  clear.
  *Test:* `tests/unit/PathWalkableTest.cpp`: floors in neighbouring columns
  20 apart in height join, and 30 apart do not; two spots on one ramp of
  normal Z 0.75, rising 28 between columns, join. Two at one height either
  side of a wall 1 thick, midway between their columns, do not; the test
  first asserts both spots exist, since a thicker wall removes one. The
  `UTA-0123` cases: spots on three 16-unit treads, rising 32, join; with the
  middle tread gone, they do not.
  *Breaks when:* the step is not checked, a ramp's rise is held to the step,
  a staircase's midway floor is not checked, or the join is not traced.

- **INV-5** — On an `EXIT_OFF_NET` map, a route found is proposed as a chain
  whose every hop is allowed (§ 4.7), from the start part's placed spot to
  the exit, each node standing `H` above its floor.
  *Test:* `tests/unit/PathSeedsTest.cpp`, through `propose` over a `Scene`
  built in memory, not partitioned: an L-shaped corridor, each leg 1500
  long, with the start and its network at one end and a MonsterEnd at the
  other, no navigation point near it. Every hop of the chain is at most 350 and traces clear,
  its side segments included;
  every node stands `H` above the floor; the last touches the exit. Then
  again with a pit across the middle of one leg, leaving a strip beside it
  that the walk graph follows: no hop crosses the pit. That strip is one spot
  wide, so where it turns the chain may only take the next spot, and there
  only the centre segments are asked to trace clear. Then again with the first
  leg's inner side a bank too steep to stand on, which the shortest walk
  hugs: no hop passes within `R` + 1 of the bank.
  *Breaks when:* a hop is not traced, so a node cuts the corner through the
  wall; a hop's side segments are not traced, so a body clips the corner;
  the 350 cap is not applied along a straight leg; a hop is not
  checked for floor, so it crosses the pit; the last spot is dropped where
  no navigation point takes its place; a hop is not checked for a slope near
  it, so one cuts the bank's end; or the search does not keep off the bank,
  so the chain must take hops along its edge.

- **INV-6** — A route through a wall is `none`, and one only through a mover
  is `mover`, with no nodes, and `moverOnly` true.
  *Test:* `tests/unit/PathSeedsTest.cpp`: INV-5's corridor, once with a solid
  wall across it, once with a mover's box across it.
  *Breaks when:* movers are never treated as solid, or a `mover` route
  proposes nodes.

- **INV-7** — The start part is what the network reaches from the start, in
  the edges' direction; on a `PARTITIONED` map whose network arrives at the
  exit the chain stops where it meets the part that reaches the exit, and a
  navigation point within 50 takes a spot's place when the hop to it is
  allowed, and only then. A point that takes a spot's place is not itself
  proposed — it is already in the map — so a proposed node stands within 50
  of a navigation point only where § 4.7's last resort takes the spot itself.
  *Test:* `tests/unit/PathSeedsTest.cpp`, through `propose`, partitioned: a
  network of two parts with one edge from the exit's part to the start's and
  none back, a MonsterEnd beside the exit's part — close enough that a
  navigation point of that part touches the exit, so § 4.7's fallback is
  offered — and a navigation point of the exit's part behind a thin wall from
  a spot on the path, within 50 of it. The route starts in the start's part;
  nodes are proposed across the gap and none further along the path than the
  spot placed for the exit's part; the walled-off point takes no spot's place;
  and no proposed node stands within 50 of any navigation point, which is what
  fails when the rule is dropped altogether.
  *Breaks when:* edges are followed both ways, which reads the exit's part as
  reachable and proposes nothing; the chain runs on through the exit's part; a
  point takes a spot's place over a hop through the wall; or the within-50
  rule is dropped altogether, which proposes a node beside the walled-off
  point — § 7's `propose a spot within 50 of a navigation point`, which
  nothing else here catches.

- **INV-8** — The file holds the fields of § 4.3, escaped, each number a
  float's shortest round-trip decimal.
  *Test:* `tests/unit/PathSeedsTest.cpp`: `toJson` for a map named with a
  quote, a backslash and an apostrophe, and a node at x one third, compared
  with a file authored by hand from § 4.3, where that x reads `0.33333334`.
  *Breaks when:* a name is written unescaped, a field is renamed, or a
  number is written as the double (`0.3333333333333333`) or with fixed
  digits.

- **INV-9** — Only `EXIT_OFF_NET` and `PARTITIONED` rows are work, a work
  row with no map file is skipped without failing the run, and a named map
  outside the work is refused with exit status 1.
  *Test:* `tests/unit/PathSeedsTest.cpp`, through `runCli` over a census
  written in the test and an install holding none of its maps: one row of
  each group and one of `NO_PATHS_BUILT`. Unnamed, standard output lists the
  two work rows, each skipped for having no file, and not the third, and the
  run exits 0; `<out>/ut-paths-summary.json` holds the same object. Naming the third exits 1, refusing it as outside the work.
  *Breaks when:* the group column is not read, a missing file fails the run,
  the summary is not written into the directory, or a named map outside the
  work is silently skipped.

- **INV-10** — The start is the first PlayerStart in the level's actor list,
  and the exits are every actor whose class descends from MonsterEnd, each at
  its resolved Location and collision size.
  *Test:* `tests/unit/PathSeedsTest.cpp`, through `sceneOf` over a map built
  with `tests/unit/BakeFixture.h` and packages declaring `Engine.PlayerStart`
  and `MonsterHunt.MonsterEnd`: two PlayerStarts; a MonsterEnd whose own
  CollisionRadius is set on the actor; and one of a MonsterEnd subclass the
  map declares. The start is the first PlayerStart; both exits are found, the
  first with its own radius.
  *Breaks when:* a later PlayerStart is taken, a subclass is missed by a
  class-name match, or the class default is read over the actor's own value.

- **INV-11** — The scene keeps only the edges a walking bot may use: every
  flag among § 3 decision 10's, and a radius and a height at least the
  body's.
  *Test:* `tests/unit/PathSeedsTest.cpp`, through `sceneOf` over INV-10's
  map with four PathNodes joined by eight reach specs, each on its own
  ordered pair of nodes: walking (1), walking and jumping (9), special (32),
  and walking, swimming, doors and player-only (85) are kept; flying (2),
  walking at a radius below 17, walking at a height below 39, and walking
  but pruned are not. `Scene::edges` holds the first four pairs and not the
  last four.
  *Breaks when:* every spec is kept whatever its flags, the radius or the
  height is not tested, or a flag the bot has, such as `R_SWIM`, `R_DOOR` or
  `R_PLAYERONLY`, refuses a spec.

- **INV-12** — An exit whose resolved `Location` reaches the world bound is
  written `offWorld` true and keeps the route `propose` gave it; every other
  exit is written false.
  *Test:* `tests/unit/PathSeedsTest.cpp`, through `propose` then `toJson`
  over a **partitioned** `Scene` carrying three exits: one at the world
  corner, one with a single coordinate at 32767 and the other two small, and
  one a spot touches. The scene is built so § 4.7's fallback goal is not
  merely offered but REACHED for the two off-world exits — which means giving
  each of them a navigation point that touches it, since without one § 4.7
  withdraws the fallback and the route would read `none`, and an off-world
  exit needs that point positioned at the bound with it — so `propose` returns
  `found` for all three. The file then carries `"route": "found"` three times,
  with `offWorld` true on the first two and false on the third. A fourth exit,
  at the world corner on a scene that is not partitioned, is written true with
  route `none`, and so are two more beside it, at the bound on Y alone and on
  Z alone below zero. A second leg runs through `sceneOf` over a map built with
  `tests/unit/BakeFixture.h`, carrying a MonsterEnd that sets no `Location` of
  its own, whose class default is at the bound: the scene's exit is read at
  the bound and the file marks it true. That leg is what the class-default
  clause below needs — a `Scene` built by hand carries no actor property, so
  `propose` and `toJson` alone cannot resolve one.
  *Breaks when:* the mark is written in place of the route, or the route is
  forced to `none` wherever the mark is set — which the three `found` routes
  catch, and which a fixture leaving the off-world exits at `none` would not;
  the bound is tested at 32768, which misses the maps recording one unit
  inside it; all three coordinates are required, which misses a position
  clamped on one axis; or the mark is read from the actor's own property
  alone, which misses an exit positioned from its class default.

- **INV-13** — On a `PARTITIONED` map the fallback goal is keyed on a
  navigation point that touches the exit, never on the one nearest it. Where no
  navigation point touches the exit, the path reaches the exit's own spots or
  the route is not `found`.
  *Test:* `tests/unit/PathSeedsTest.cpp`, through `propose`, over three
  **partitioned** scenes. The first is INV-7's, with two changes that make it
  discriminate: its exit's cylinder is tall and thin, and the navigation point
  that touches the exit is offset from the exit centre mostly vertically, so
  it touches while lying further away in 3D than the horizontal window; and a
  second point, on no part the route may be built to, lies nearer the exit in
  3D and does not touch. The fallback is offered and the chain stops at the
  part that reaches the touching point, as INV-7 has it. In the second every
  navigation point is outside the exit's goal window while the network still
  reaches the point nearest it, no navigation point lies within 50 of the
  path's end, so § 4.7's substitution cannot move it, and a walkable run of
  spots leads from the start part to the exit's own spots: the route is `found`
  and the chain's last node touches the exit. The third keeps the second's
  network and walls the exit's spots off from the start part: the route is
  `none`, not `found` from a fallback goal.
  *Breaks when:* the fallback is offered on the network's reach alone, which
  returns `found` in the second scene with the chain ending at the fallback
  instead of at the exit; or it is keyed on the point nearest the exit rather
  than one that touches it, which the first scene's second point catches; or
  the touch is compared as a 3D distance rather than § 4.6's cylinder, which
  the first scene's tall thin exit catches; or the fallback is dropped
  outright, which turns the first scene's economical bridge into a chain run
  all the way through the exit's part.

- **INV-14** — Every exit whose route is `none` carries the first word of
  § 4.7's Why no route that holds, and every other exit carries `null`.
  *Test:* `tests/unit/PathSeedsTest.cpp`, through `propose` then `toJson`.
  INV-5's corridor with no wall writes `null`, and so does INV-6's mover
  corridor. INV-6's walled corridor writes `walled`. That corridor with a
  teleporter on a spot of the start's side, more than one join from every
  source, writes `teleporter`, and again with the teleporter on the exit's
  side, more than one join from every goal spot, instead. That corridor with a
  mover box over spots of the start's side, not across the wall, writes
  `mover`; with both that box and a teleporter it writes `teleporter`. A
  teleporter beyond § 4.6's placing window from every spot leaves the walled
  corridor `walled`. Not partitioned, an exit at the world corner writes
  `exitOffGraph`. INV-12's partitioned scene, with its corridor cut between
  the two parts, has fallback goal spots for the corner exit that the start
  cannot reach, and writes `walled`, not `exitOffGraph`. A partitioned scene
  where a navigation point touches the corner exit, and every point from which
  the network reaches it is in the start part or placed on no spot, has an
  empty goal set and writes `exitOffGraph`. A scene whose start and network
  lie beyond placing's window from every spot writes `startOffGraph`, with
  the corner exit too.
  A second leg runs through `sceneOf` over a map built with
  `tests/unit/BakeFixture.h`, carrying an actor of a class the map declares
  under `Engine.Teleporter`, whose `Location` is its class default:
  `Scene::teleporters` holds that Location.
  *Breaks when:* a word is written on a `found` or `mover` route; the exit's
  region is not searched, which the exit-side teleporter catches; a region
  stops one join from a source or goal, which both teleporters catch; `mover`
  comes before `teleporter`; a teleporter placed on no spot counts; the
  fallback goal is left out of `exitOffGraph`'s test, which the cut INV-12
  scene catches; `exitOffGraph` is keyed on no navigation point touching the
  exit rather than on the goal set being empty, which the touched but
  unreached corner exit catches; `exitOffGraph` is tested before
  `startOffGraph`; or a
  teleporter is found by class name rather than ancestry, or read from its
  own property alone.

- **INV-15** — The walk grid lays no column outside ±32768 on X or Y, every
  column it lays stands where the whole box's grid puts it, and
  `WalkGraph::origin`, `columns` and `rows` index the laid columns alone.
  *Test:* `tests/unit/PathWalkableTest.cpp`, over `walkGraph`, each world a
  room 100 high whose floor is at `z = 0`. A room from X 32000 to 33000,
  with the points' box starting at X 32000: a spot stands at X 32768, and no
  spot stands past it. A room from X -33000 to -32000, with the box starting
  at X -33010: the lowest spot stands at X -32754, 14 inside the bound and on
  the box's grid, not at -32768. A room from X 0 to 256 and Y 0 to 256, with
  the box reaching from X -40000 to 40000: `columns` is at most 2049. The same
  room with the box reaching from Y -40000 to 40000 instead: `rows` is at most
  2049. In both, the spots stand at the same centres as the same room with
  the box from 0 to 256, and `place` at each spot's centre returns that spot.
  *Breaks when:* columns past the bound are laid, or the whole box's index
  space is kept, which the far boxes' `columns` and `rows` catch; only X is
  bounded, which the box far on Y catches; `origin` is left at the box's
  corner while the index space shrinks, which `place` catches; the box's
  corner is clamped to the bound rather than whole columns skipped, which
  moves the low room's spots onto -32768; or the bound is 32767 rather than
  32768, which drops the high room's spot at X 32768.

- **INV-16** — The scene drops an `R_SPECIAL` edge leaving a teleporter
  that starts switched off and that no other actor's event names. It keeps
  every other edge § 3 decision 10 keeps.
  *Test:* `tests/unit/PathSeedsTest.cpp`, through `sceneOf`, over INV-10's
  map with four teleporters of a class the map declares under
  `Engine.Teleporter`. Each has one special (32) spec to a PathNode and one
  back.
  - A has `bEnabled` false and a `Tag` that no event names.
  - B has `bEnabled` false and a `Tag` that a Trigger's `Event` names in
    other case.
  - C has `bEnabled` false and a `Tag` named only by element 3 of a
    Dispatcher's `OutEvents`.
  - D has `bEnabled` false and a `Tag` that only D's own `Event` names.
  A second PathNode takes a walking (1) spec from A.
  `Scene::edges` holds both of B's and C's edges, the edges arriving at A
  and D, and A's walking edge. It does not hold the special edges leaving
  A or D.
  *Breaks when:*
  - every edge at a switched-off teleporter is dropped, which B catches;
  - an edge arriving at one is dropped, which A's arriving edge catches;
  - tags are compared case-sensitively, which B catches;
  - `OutEvents` is not read, or only element 0 is, which C catches;
  - a teleporter counts as naming itself, which D catches;
  - nothing is dropped, which A catches;
  - a walking edge leaving A is dropped, which A's walking edge catches.

## 6. Failure modes

| When | What happens |
|---|---|
| The map has no file at `<install>/Maps/<map>.unr` | It is skipped and named in the output; the run does not fail |
| The map does not open or read | That map is refused with the reason; no file is written |
| `buildCollision` refuses the level's `Model` | That map is refused, naming the node |
| The map has no PlayerStart, or no MonsterEnd | That map is refused; `--suspect-spots` refuses only the first (`UTA-0539`) |
| An exit is off the world (§ 4.6) | `offWorld` is true; it is searched like any other and keeps § 4.7's route. Its map is `EXIT_OFF_NET` by § 2 item 1's definition unless a second exit is near the network, so that route is `none` |
| Neither the start nor any node of its part is on the walk graph | Every exit's route is `none`, and its `noRoute` is `startOffGraph` |
| The level tree's points reach past ±32768 on X or Y | No column is laid past it (§ 4.5), so no spot stands there. A tree wholly past it has no spots, so the row above applies |
| A mover's tree or shape refuses | That map is refused, naming the actor |
| The out directory cannot be written | That map is refused; the others go on |

## 7. Tests

**Unit, on every CI leg:** `tests/unit/CoreMd5Test.cpp` for INV-1;
`tests/unit/PathTraceTest.cpp` for INV-2; `tests/unit/PathWalkableTest.cpp`
for INV-3, INV-4 and INV-15; `tests/unit/PathSeedsTest.cpp` for INV-5, INV-6, INV-7,
INV-8, INV-9, INV-10, INV-11, INV-12, INV-13, INV-14 and INV-16.
Each is seen failing before the code it locks exists. Trees and scenes are
built in memory, with `tests/unit/PathFixture.h`, so only INV-9, INV-10,
INV-11, INV-16, and the second legs of INV-12 and INV-14, need an install or a fixture
map.

**Real-asset tier, local only:** `tests/real/RealPathSeedsTest.cpp` runs over
every map in the install holding a MonsterEnd. It prints `Botpack.TMale1`'s
resolved CollisionRadius, CollisionHeight and MaxStepHeight (§ 3 decision
4's numbers), spots found, the
floor normal Z under every PlayerStart and PathNode (the check on § 3
decision 6), each PlayerStart's Location above its floor (the check on § 3
decision 4), and exits by route. It needs running with `!`: the session's
memory guard stops long runs.

**Mutation, by hand** (`CLAUDE.md` § Build and test): descend the far part
first; drop `outside` at a split; seat the spot on the floor; drop the
ceiling probes; reverse the slope test; skip the step check; hold a ramp to
the step; skip the join trace; skip the hop trace; lift the 350 cap; skip
the hop's floor check; drop the last node; propose a spot within 50 of a
navigation point; substitute a point without checking its hop; run a
`PARTITIONED` chain on to the exit; never block movers; follow edges both
ways; write a name unescaped; write the double; ignore the group column;
fail the run on a missing file; skip the directory summary; take a later
PlayerStart; read the class default over the actor's own value; keep a
flying spec; skip the radius test; skip the height test; refuse a special
spec; drop `R_SWIM` from the bot's flags; test the world bound at 32768;
require all three coordinates at the bound; write the off-world mark in place
of the route; force an off-world exit's route to `none`; read the mark from
the actor's own property alone; offer the fallback goal on the network's reach
alone, without a navigation point touching the exit; key it on the navigation
point nearest the exit rather than one that touches it; compare that touch as
a 3D distance rather than § 4.6's cylinder; write a `noRoute` word on a
routed exit; skip the exit's region; stop a region one join out; put `mover`
before `teleporter`; count a teleporter placed on no spot; leave the fallback
goal out of `exitOffGraph`; key `exitOffGraph` on a touching navigation point
rather than an empty goal set; test `exitOffGraph` before `startOffGraph`;
find a teleporter by class name;
read a teleporter's own `Location` alone; lay columns past the world bound;
bound only X; keep the whole box's index space; leave `origin` at the box's
corner; clamp the box's corner rather than skipping whole columns; bound the
columns at 32767. Each must be killed by the
invariant that names it.

## 8. Alternatives considered (and rejected)

- **A swept cylinder against the tree.** Exact, and UTA-0017's to build for
  the game. A sampled body is enough here: UT's editor links the nodes, and
  UT_MonsterHunt's census re-run measures the result.
- **Seeds at a grid over every walkable spot.** It would flood the map and
  UT_MonsterHunt's 900-seed cap, and most seeds would repeat the network.
- **Jumps and drops.** More routes, but a route a bot cannot take proposes
  nodes UT's linker will not join. Conservative walking cannot.
- **A library under `src/`.** No runtime target needs this, and its one
  caller is this tool. A second caller, such as UTA-0060, moves it.
- **SHA-256 in place of MD5.** The format is agreed as MD5 (§ 3 decision 2).
- **A more compact walk graph** in place of § 4.5's bound, such as every
  spot's joins in one array. A map whose geometry reaches far past the world
  still lays more columns than any store holds, so it would not have fixed
  ROADMAP UTA-0140.
- **Clamping the box's corner to the bound.** On a map whose box reaches past
  the low bound it moves every column, and so every spot on that map.
  Skipping whole columns leaves each in-world spot where it stood.
- **Bounding the box's height too.** A column's cost is its floors, which the
  geometry bounds, and moving where the scan starts could change a column's
  top floor for no measured gain.

## 9. Out of scope

- Routing through lifts, teleporters and shot triggers — UT_MonsterHunt's
  GAME-0001, GAME-0004 and GAME-0053. Naming a teleporter or a mover as what
  a region meets is § 4.7's; following one is not.
- A `noRoute` word in `ut-paths-summary.json`. A map's exits can carry
  different words, and the per-map file already holds each.
- Their `PAWN_ANCHORED_NO_ROUTE` group — unexplained, and no node is known to
  help it (ROADMAP UTA-0121).
- Maps outside § 4.2's work groups. No per-map file is written for them, so
  `offWorld` does not reach the off-world maps UT_MonsterHunt's census files
  under `ENDNODE`; their census separates those by its own `endnodedist`
  column (ROADMAP UTA-0127).
- Where an off-world exit was meant to stand — ROADMAP UTA-0128.
- Body-against-level collision for the game — UTA-0017.
- Decoding reach-spec flags and sizes past the tests § 3 decision 10
  makes — UTA-0085.
- A tag fired from a class's own script, and a Trigger that switches a
  teleporter back off. Reading the map cannot see either (ROADMAP UTA-0142).
- Writing a map file, or linking nodes — UT_MonsterHunt's and UT's editor's.

## 10. What checks this

| Rule | What catches a breach |
|---|---|
| INV-1 | `tests/unit/CoreMd5Test.cpp`, a unit test |
| INV-2 | `tests/unit/PathTraceTest.cpp`, a unit test |
| INV-3, INV-4, INV-15 | `tests/unit/PathWalkableTest.cpp`, a unit test |
| INV-5, INV-6, INV-7, INV-8, INV-9, INV-10, INV-11, INV-12, INV-13, INV-14, INV-16 | `tests/unit/PathSeedsTest.cpp`, a unit test |
| § 3 decisions 4 and 6 hold on real maps | **Partial:** `tests/real/RealPathSeedsTest.cpp` prints them; no CI leg runs it |
| Proposed nodes help a bot reach the exit | **nothing** here — UT_MonsterHunt's census re-run (GAME-0095) is the measure |

## 11. Cross-doc impact

- `CHANGELOG.md` — an `### Added` entry.
- `tools/ut-dump/main.cpp`, `tools/ut-bake/Cli.cpp` — their escaper copies
  are replaced by `tools/common/Json.h`.
- ROADMAP UTA-0121 — a note naming the output directory, sent to
  UT_MonsterHunt when this ships (their GAME-0095).
- UT_MonsterHunt's census will read `offWorld` to set these maps aside, so
  `ut-paths`' remaining `none` rows mean a route we failed to find (their
  GAME-0097, ROADMAP UTA-0127). Agreed with them 2026-09-12; their parser
  does not read the field yet, and `schema` staying 1 is what lets it go on
  working until it does.
- UT_MonsterHunt asked for `noRoute` on their GAME-0095, to send each
  no-route map to a fix by cause: their GAME-0001 for lifts, GAME-0004 for
  teleporters, ROADMAP UTA-0123 for stairs (ROADMAP UTA-0139). Their
  `analysis/seedpaths.py` reads `md5` and `nodes` only, so the new key breaks
  nothing there.
- UT_MonsterHunt's GAME-0118 route file check keeps flag 32 too. When
  INV-16 ships, they decide whether its `file_version` moves (ROADMAP
  UTA-0142).

## 12. Cold-eyes loop log

Rows live in `../reviews/UTA-0121-bot-path-seeds-loop-log.md`.

## 13. Resource cost

- No new dependency. One new tool target.
- The walk graph holds one record per spot and its edges, for one map at a
  time, and is freed before the next.
- The walk grid covers no more than the world, whatever a map's geometry
  reaches (§ 4.5). Before that bound, a map whose geometry reached far past
  the world built a grid too large to hold; ROADMAP UTA-0140 has the
  measurement.
- § 3 decision 4's numbers come from a scratch probe reading the install's
  own class defaults with `upkg::readAncestry` and
  `upkg::effectiveDefaults`. It is not in this repository;
  `tests/real/RealPathSeedsTest.cpp` prints them again.

## 14. Open questions

1. **What size UT's editor tests a seed at while it builds paths.** No
   source reached here says. Its `Engine.Scout` defaults to CollisionRadius
   52 and CollisionHeight 50, larger than § 3 decision 4's body, so a node
   that body fits may not fit a Scout. UT_MonsterHunt's census re-run is what
   shows it (their GAME-0095).

UT_MonsterHunt confirmed on 2026-09-11 the details the agreed format left
unsaid: the MD5's file and form (§ 4.3), the map list and `-BP` rows
(§ 4.2), `moverOnly` (§ 4.3), and the start and exits (§ 4.6).
