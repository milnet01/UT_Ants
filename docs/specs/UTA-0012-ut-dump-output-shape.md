# UTA-0012 — `ut-dump`: the output-shape contract

**Status:** accepted (2026-09-25). **No `review-contract` gate ran**, by the
user's decision of 2026-09-25: the consumer checked every key its code reads
against § 4, and INV-4 fails on any key change the list does not carry.
Recorded here so an ungated document is never mistaken for a converged one.
**Kind:** implement.
**Source:** ROADMAP UTA-0012 (design-2026-09-03), scoped by the user
2026-09-21.

**Pairs with:** UT_MonsterHunt's `docs/ut-dump-output-shape.md`, the draft
this document takes as input (scope decision 1), and their GAME-0124, the
second reader § 4.10 names.
**Related:** UTA-0172 owns `wiring.actors`. UTA-0203 (`packages[]` order) is
settled by § 4.3. UTA-0189 and UTA-0198 add keys under § 4.9's rule.

**Layman:** Write down exactly what the map-inspection tool prints and what
each part means, so the programs that read it keep working when the tool
changes.

---

## 1. Goal

A consumer can read `ut-dump`'s output from this document alone. It knows
which keys it may rely on, what each means, how a package is identified, and
when a change to the tool can break it.

## 2. Problem

`ut-dump` is mentioned across `docs/specs/` and is the subject of none of
them. So its output has no contract, though UT_MonsterHunt builds its map
checks on it. The only written description is their draft. It records what
they observed, not what we guarantee.

Three gaps follow, each measured or reported:

- **Order.** `packages[]` comes back sorted by path, not in argument order.
  Nothing tells a consumer (UTA-0203).
- **Silent drops.** An actor whose class chain cannot be walked to the root
  is not a navigation node. `unav`'s `descendsFromNavigationPoint` returns
  false for it. Nothing in the default output counts such actors, so an
  undercounted graph reads as a small one.
- **Versioning.** `schema` has stayed 1 while `surfaces`, `monsters`,
  `levelInfo`, `levelSummary` and `wiring.actors` were added. No rule says
  whether that was right.

## 3. Scope decisions (agreed with the user)

**Provenance.** Decision 1 and the requirements in decisions 3, 5 and 6 are
the user's, from 2026-09-21, recorded on ROADMAP UTA-0012. Decisions 2, 4 and
7 are the session's calls, made against the evidence named beside each, and
are put to the consumer in this draft.

1. **This project owns the contract; the consumer's draft is input.** Their
   document says what they saw. This one says what we promise. Where the two
   differ, this one is right and the difference is named (§ 8).

2. **Every key the tool emits is contracted.** Their draft pinned a narrow
   set and left `file`, `ok`, `bytes`, `exports` and `imports` out. But
   `file` is the only identity a package has, and an uncontracted key that a
   consumer reads is the problem this item exists to fix. So nothing emitted
   is incidental. A key is either in § 4 or not emitted.

3. **Identity, never position.** Every element that a consumer must match to
   something else carries its own identity. A package carries `file`. A
   navigation node carries `export`. A consumer that zips an array against its
   own list is outside this contract.

4. **Adding a key does not bump `schema`.** Removing, renaming or retyping a
   key, or changing what a key means, does. A consumer ignores keys it does
   not know. This makes the history right: every key added so far was
   additive (§ 4.9).

5. **Anything dropped is counted.** Where the tool reads something and drops
   part of it, the same object carries a count of what was dropped, whatever
   the reason. This is UT_MonsterHunt's GAME-0160 lesson made a house rule,
   not one key's habit. § 4.8 lists the counts, and adds the one missing.

6. **A second reader is named as a consumer.** UT_MonsterHunt's GAME-0124
   reads `--nav-graph` so that something other than the engine reads the
   file. § 4.10 lists what it binds to. Their reason: in a year, whoever
   maintains `ut-dump` will have forgotten a second reader exists.

7. **`classCounts` counts every export, not every actor.** Their open
   question 4. It answers "what is in this file", which a package with no
   Level can also answer. An actor-by-actor list is `wiring.actors`
   (UTA-0172), behind `--wiring-graph`.

## 4. Design

### 4.1 Invocation

```
ut-dump [--install <root> | --system <dir>] [--nav-graph] [--wiring-graph] [--wiring-classes <classes>] [--surface-list] [--node-polygons] [--lighting] [--brushes] [--zone-at <points>] [--zone-at-file <file>] [--embedded] [--lights] [--light-at-file <file>] [--ndjson] <package|directory>...
```

- `--install` names the install's root. Added by `UTA-0206`. It is searched
  through `ubake`'s `Install`, the code `ut-bake` uses: `System`, `Maps`,
  `Textures`, `Sounds` and `Music`, in the game's `Paths` order. Some maps'
  classes live in a texture package, which only this finds. With no `Engine`
  package found, the tool writes the warning `--system` writes (UTA-0265).
- `--system` names a directory scanned, not recursively, for `.u` files, by
  extension case-folded. They resolve class ancestry across packages. With
  none found, the tool writes a warning to stderr and continues.
- Giving both is a usage error. Giving neither is allowed: no `Engine`
  package is then found, so the run writes the UTA-0265 warning.
- Either way, a class an import names under `UnrealI` that `UnrealI` lacks is
  found in `UnrealShare` (`UTA-0005` § 4.6).
- A directory argument contributes each regular file directly inside it. It
  is not recursed. Any regular file is dumped, whatever its extension.
- `--nav-graph` adds `nav.nodeList` and `nav.edgeList` (§ 4.6).
- `--wiring-graph` adds `wiring.chainsUnresolved` and `wiring.actors`
  (UTA-0172).
- `--wiring-classes` limits `wiring.actors` to the classes it names, keeping
  every actor whose chain is cut short, and implies `--wiring-graph`
  (UTA-0172 § 4.2, UTA-0508). A list naming no
  class is a usage error.
- `--surface-list` adds `surfaces.list` (§ 4.5, UTA-0213).
- `--node-polygons` adds `surfaces.nodePolygons` (§ 4.5, UTA-0523).
- `--lighting` adds `lighting` (§ 4.7d, UTA-0360).
- `--brushes` adds `brushes` (§ 4.7e, UTA-0361).
- `--zone-at` and `--zone-at-file` add `zoneAt` (§ 4.7f, UTA-0497). A
  point that does not read, or a file that does not open, is a usage error.
- `--embedded` adds `embedded` (§ 4.7g, UTA-0522).
- `--lights` adds `lights` (§ 4.7h, UTA-0669).
- `--light-at-file` adds `lightAt` (§ 4.7i, UTA-0670). Its points are
  written as `--zone-at-file`'s. A point that does not read, or a file that
  does not open, is a usage error.
- The exit code is 0 when every package was attempted, including packages
  that did not open. 1 is output that could not be written, said on stderr
  (UTA-0553). 2 is a usage error, with no output on stdout.

### 4.2 The envelope

The document form:

```json
{"schema": 1, "packages": [ <package>, ... ]}
```

`--ndjson` writes the same objects one per line: first `{"schema":1}`, then
one package per line, each byte-equal to the document form's element with
layout removed. There is no end marker. Completeness is the exit code.

Whitespace and key order are layout, not contract.

### 4.3 Identity and order

- **A package is identified by `file`**: the path as walked, a directory
  argument joined with the entry's name. It is not canonicalised.
- **`packages[]` is in ascending path order**, as `std::filesystem::path`
  compares, over every file from every argument together. It is not argument
  order. This settles UTA-0203: the sort stays, because two runs over one set
  of files then produce the same document whatever order the files were named
  in.
- **A navigation node is identified by `export`**, its index in the
  package's export table. Its position in `nodeList` is meaningful only
  inside that one object, where `edgeList` refers to it.

### 4.4 One package

A package that did not open:

| Key | Type | Meaning |
|---|---|---|
| `file` | string | § 4.3 |
| `ok` | `false` | |
| `error` | string | `unreadable or empty` when no bytes were read, else `package did not open` |

No other key is present.

A package that opened carries these, in this order:

| Key | Type | Meaning |
|---|---|---|
| `file` | string | § 4.3 |
| `ok` | `true` | |
| `bytes` | integer | the file's size |
| `exports`, `imports` | integer | the lengths of the two tables |
| `importedPackages` | array of string | the distinct outermost package names in the import table, ascending bytewise, spelled as stored. A texture's group is not a package (UTA-0070) |
| `classCounts` | object, string → integer | for every export, the name of its class, counted. An export whose class reference is null, such as a class object, counts under `None`, and one whose class cannot be named counts under `?`. The counts sum to `exports` |
| `level` | object or `null` | § 4.5. `null` when the package has no `Level` export, and then no key below is present |

A package whose `Level` export does not read carries `level: null` and
`levelError`, a string, and no key below it.

Otherwise, after `level`: `surfaces` (and `surfacesError` when it is null),
`levelInfo`, `levelSummary`, `monsters`, `nav`, `wiring`, `exits`,
`waypoints`, `playerStarts` (and `playerStartsError` when it is null), and
under `--lighting` only `lighting` (and `lightingError` when it is null),
under `--brushes` only `brushes`, and under `--zone-at` or `--zone-at-file`
only `zoneAt` (and `zoneAtError` when it is null), and under `--embedded`
only `embedded` (and `embeddedError` when it is null), and under
`--lights` only `lights` (and `lightsError` when it is null), and under
`--light-at-file` only `lightAt` (and `lightAtError` when it is null), as
§ 4.5 to § 4.7i give them.

### 4.5 Level, surfaces, credits and monsters

- **`level`**: `actors`, the Level actor list's populated entries; `rawSlots`,
  its raw length; `reachSpecs`, the length of its ReachSpec array;
  `chainsUnresolved`, § 4.8's new count; and `propertiesUnread`, § 4.8's
  count added by UTA-0224. All integers.
- **`surfaces`**: `{total, withLightMap, lightMaps, byTextureAndFlags}`.
  `total` is the Model's surface count. `withLightMap` and `lightMaps` are
  § 4.7d's, without `--lighting` (UTA-0513): 0 on a map whose lighting was
  never built. `byTextureAndFlags` is one row per distinct (texture name,
  `polyFlags`) pair, ascending by that pair: `{texture, polyFlags, surfaces,
  drawnNodes}`. `texture` is the object name alone, not package-qualified.
  `drawnNodes` counts BSP nodes of three or more vertices that use the
  surfaces. `null`, with `surfacesError`, when the level names no Model
  export or the Model does not read (UTA-0201).
- **`surfaces.list`**, under `--surface-list` only: one row per surface, in
  index order: `{index, texture, polyFlags, brush, brushPoly, base, normal,
  drawnNodes, zones}`. `polyFlags` is the flags the map was built with. `brush` is
  the owning actor's name, or `null` where the surface stores none;
  `brushPoly` is that brush's polygon index. `base` and `normal` are
  `[x, y, z]`, or `null` where the stored index is out of range. `drawnNodes`
  counts as above, for this surface alone (UTA-0213). `zones` lists, once
  each and ascending, the zone each of those nodes faces, its `iZone[1]`;
  empty where no node draws the surface (UTA-0380).
- **`surfaces.zones`**, under `--surface-list` only: one `{zone, zoneActor}`
  per entry of the Model's zone table, in order. `zoneActor` is `{export,
  name, class}`, or `null` where the zone names no actor of this map
  (UTA-0380).
- **`surfaces.nodePolygons`**, under `--node-polygons` only: one row per
  drawn node, in node index order: `{node, surface, zone, vertices}`. A
  drawn node has three or more vertices and a surface index in range.
  `zone` is the zone the node faces, its `iZone[1]`. `vertices` is the
  node's corners in world space, each `[x, y, z]`, in stored order, or
  `null` where a stored index is out of range (UTA-0523).
- **`levelInfo`, `levelSummary`**: `{title, author}`, each a string or
  `null`. The values are the map's own stored ones: `null` means the map sets
  none. `levelInfo` reads the LevelInfo named in the level's actor list;
  `levelSummary`, the first `LevelSummary` export. Either object is `null`
  when there is no such export or its properties do not read (UTA-0101).
- **`monsters`**: `{factories, capacity, unlimitedFactories,
  unknownCapacityFactories, placedPawns, unresolvedActors}`, all integers.
  The monster rule and the counting rule are UTA-0173's, in `writeMonsters`'
  own comment. This document pins the key names and the types.

### 4.6 `nav`

`null` when the navigation graph did not build. Otherwise `{nodes, edges,
discardedEndpoints, nodesWithNoExit}`, all integers:

- `nodes`, `edges`: `unav::buildNavGraph`'s node and edge counts.
- `discardedEndpoints`: reach-spec endpoints that resolved to no node. It
  counts endpoints, not specs.
- `nodesWithNoExit`: nodes with no outgoing edge.

With `--nav-graph`, also:

- **`nodeList`**: `[{export, name, class, location, paths, upstreamPaths,
  prunedPaths, zone}]`, in ascending `export` order. `name` is the actor's object
  name. `class` is its class name, as stored. `location` is the stored
  `Location` as `[x, y, z]`, or `null` when none is stored (UTA-0189).
  `paths`, `upstreamPaths` and `prunedPaths` are the node's own stored slots
  of those arrays, in slot order: integers, each the file's index into the
  level's reach-spec array. A slot the file does not store is left out
  (UTA-0198). The list holds unwired points too: a monster Spawnpoint or a
  JumpSpot with no stored `paths` or `upstreamPaths` sits beside wired
  nodes. A consumer building a route graph filters on those slots.
  UT_MonsterHunt measured the cost of not doing so (their GAME-0160).
  `zone` is as in `playerStarts` (UTA-0669). It is `null` where the node
  stores no `location`, lands in no zone, or the level's Model, zones or
  actors do not build.
- **`edgeList`**: `[{from, to, distance, collisionRadius, collisionHeight,
  reachFlags, pruned, spec}]`, all integers. `from` and `to` are positions in
  this object's `nodeList`. `spec` is the reach spec's index in the file's
  array, which is what `paths` holds, so the two join on it (UTA-0198). The
  rest are the reach spec's own fields, undecoded and unfiltered. `pruned` is
  the file's byte, not a boolean.

An `edgeList` position is not the file's reach-spec index. The graph drops a
spec with an unresolved endpoint and groups the rest by `from`. Join on
`spec`, never on position.

### 4.7 `wiring`

`null` when the wiring graph did not build. Otherwise `{nodes, edges,
dangling}`. `nodes` and `edges` are integers. `dangling` is `[{class,
event}]`: `event` names a tag no actor carries, and `class` is the class of
the actor firing it. `?` when the class cannot be named.

With `--wiring-graph`, `chainsUnresolved` and `actors` follow. UTA-0172 owns
both. This document restates neither.

### 4.7a `exits`

Added by `UTA-0189`. A map's element carries `exits` after `wiring`, with no
flag. It is `[{export, slot, name, class, location, tag, triggerType,
damageThreshold, bInitiallyActive, propertiesRead, chainEnd, collisionRadius,
collisionHeight}]`, in ascending `export`
order: every level actor whose own class name is `MonsterEnd`,
`MonsterEndSB` or `MonsterArenaEnd`, compared case-insensitively. `class`
keeps the stored case: MH-MayhemCastleV2 stores `monsterend`, so a consumer
compares it case-insensitively too. These are
Triggers, so `nodeList` never holds them. `location` is as in `nodeList`.
`tag` is resolved through the class family's defaults, as `wiring.actors`
resolves it: a Tag is usually the class default and stored on no actor. It
is `""` when neither sets one.

`slot` (an integer) was added by `UTA-0481`, after `export`. It is the
actor's index in the level's actor array. Null slots are skipped and the
rest keep their number, so ascending `slot` is the order a T3D export lists
the actors in, which `export` order is not. An actor named in two slots
has its first. The UTA-0481 case in `tests/unit/DumpCliTest.cpp`
asserts it here, in `playerStarts` and in `brushes`.

`triggerType` (an integer, `ETriggerType`: 4 is `TT_Shoot`),
`damageThreshold` (a number) and `bInitiallyActive` (a boolean) were added by
`UTA-0130`, resolved the same way, and are `null` when neither the actor nor
its class family sets one. MonsterEndSB's `TakeDamage` wins the map only when
`bInitiallyActive` holds, `triggerType` is 4 and a hit reaches
`damageThreshold`.

`propertiesRead` (a boolean) was added by `UTA-0224`. It is `false` when the
actor's own property block does not read. The exit is still listed, and its
fields are then its class family's defaults, not its own.

`chainEnd` (a string) was added by `UTA-0409`. It is
`wiring.actors`' `chainEnd` for the exit's class: anything but `root` means
the class defaults were read in part or not at all, so a `""` tag or a `null`
field is not an answer.

`collisionRadius` and `collisionHeight` (numbers) were added by `UTA-0483`,
last in each element, resolved as `triggerType` is, and `null` when neither
the actor nor its class family sets one. A player wins by touching this
cylinder, and some maps make it far wider than the actor. The UTA-0189
case in `tests/unit/DumpCliTest.cpp` asserts both.

### 4.7b `waypoints`

Added by `UTA-0332`. A map's element carries `waypoints` after `exits`, with
no flag. It is `[{export, name, class, location, position, propertiesRead,
chainEnd}]`, in ascending `export` order: every level actor whose own class
name contains `MonsterWaypoint`, compared case-insensitively —
`MonsterWaypoint`, `MonsterWaypointSB` and `TriggerMonsterWaypoint` among
them. `class`, `location`, `propertiesRead` and `chainEnd` are as in `exits`.

`position` is the actor's `Position`, an integer, resolved through the class
family's defaults as `exits`' `tag` is: `MonsterWaypoint` defaults it to 1, so
an actor storing none is 1. It is `null` when neither the actor nor its class
family sets one. MonsterHunt's bots seek the waypoint numbered one past the
last they reached, so a gap or a repeat in `position` strands them.

### 4.7c `playerStarts`

Added by `UTA-0335`. A map's element carries `playerStarts` after
`waypoints`, with no flag. It is `[{export, slot, name, class, location, zone,
zoneActor, waterZone}]`, in ascending `export` order: every level actor of
`Engine.PlayerStart` or a class descending from it, by ancestry rather than by
name. `slot`, `class` and `location` are as in `exits`.

`zone` is the zone index the BSP walk lands `location` in — `umap::roomAt`,
which the baker and the renderer share. `zoneActor` is `{export, name,
class}` for that zone's entry in the Model's zone table, or `null` when the
entry names no actor of this map; the LevelInfo's settings then apply, as
`ULevel::GetZoneActor` does. `waterZone` is a boolean: the zone actor's
`bWaterZone`, else the LevelInfo's, each resolved through its class
defaults — the baker's own resolution (`ubake::buildZones`). `zone`,
`zoneActor` and `waterZone` are all `null` when the actor stores no
`Location` or lands in no zone.

`playerStarts` is `null`, with `playerStartsError` a string, when the level's
Model does not read, its zones do not build, or its actors do not build.

### 4.7d `lighting`

Added by `UTA-0360`, under `--lighting` only, after `playerStarts`. It says
where a map's light comes from. It is `{surfaces, withLightMap,
withLightActors, lightMaps, lightBitsBytes, lightActorRefs, levelBrightness,
zones}`.

- `surfaces` is the Model's surface count.
- `withLightMap` counts surfaces whose `iLightMap` resolves into the Model's
  lightmap table.
- `withLightActors` counts those whose lightmap entry's `iLightActors` is not
  -1: some light reaches them.
- `lightMaps`, `lightBitsBytes` and `lightActorRefs` are the sizes of the
  Model's lightmap table, lightmap bytes and light-actor list.
- `levelBrightness` is the LevelInfo's `Brightness` as the baker reads it
  (`ubake::levelBrightnessOf`): through its class defaults, else 1; not
  finite is 1, negative is 0. UT99 scales every light actor by it, and not
  zone ambient (UTA-0156 § 4.5). Added by `UTA-0669`.
- `zones` is `[{zone, zoneActor, ambientBrightness, ambientHue,
  ambientSaturation}]`, one per zone of the Model, in index order.
  `zoneActor` is as in `playerStarts`. The three ambient bytes are the
  baker's own resolution (`ubake::buildZones`): the zone actor's, else the
  LevelInfo's, each through its class defaults.

`lighting` is `null`, with `lightingError` a string, when the level's Model
does not read or its actors do not build.

### 4.7e `brushes`

Added by `UTA-0361`, under `--brushes` only, after `lighting`. It holds what
UT_MonsterHunt's wall, lift and blocker tools read from a T3D export
(GAME-0032). It is `{list, blockers, actors}`. Each element of the three
arrays opens `{index, slot, name, class, location}`: the actor's export
index, its `slot` as in `exits` (`UTA-0481`), its name, its class's name,
and `[x, y, z]`. Values come
from the actor, else its class family's defaults. Where neither stores a
`Location`, `Rotation`, `PrePivot`, `CsgOper` or `PolyFlags`, UT99's zero
applies; where neither stores a scale, it is unit with no shear.

- `list` holds every actor whose class chain reaches `Brush`, movers
  included. After the opening keys: `objectFlags` (the export's object flags,
  raw), `mover` (the chain reaches `Mover`),
  `csgOper` and `polyFlags` (the brush's own integers; `CsgOper` 0 is the
  editor's builder brush), `rotation` as `[pitch, yaw, roll]`, `mainScale`
  and `postScale` as `{scale: [x, y, z], sheerRate, sheerAxis}`, `prePivot`,
  `keyRot` (the array indices of the `KeyRot` slots stored), `polygons` and
  `polygonsError`.
- `polygons` is the brush's own polygons, before the BSP cut them, read
  through its `Brush` Model's `Polys`: `[{vertices, flags, texture}]`.
  `vertices` are in brush space, in stored order. `flags` is the polygon's
  authored `PolyFlags`, not the built surface's (§ 4.5). `texture` is an
  object name, or `null`. A brush storing no `Brush`, or a `None` one, has
  `polygons` `[]`. Where the Polys do not read, or the `Brush` comes from
  a class default in another package, which is not read (UTA-0553), or
  the package's brushes together pass `BRUSH_CORNER_LIMIT` (UTA-0710),
  `polygons` is `null` and `polygonsError` says why; otherwise
  `polygonsError` is `null`.
- `blockers` holds every actor whose chain reaches `BlockAll`,
  `BlockPlayer` or `BlockMonsters`, with `collisionRadius`,
  `collisionHeight`, `bBlockActors`, `bBlockPlayers` and `bCollideActors`
  (UTA-0678), each `null` where neither the actor nor its class stores it.
- `actors` holds every actor not in `list`, blockers included, with the
  opening keys alone.

### 4.7f `zoneAt`

Added by `UTA-0497`, under `--zone-at` or `--zone-at-file` only, after
`brushes`. It answers UT_MonsterHunt's question of which spots are under
water (GAME-0284). A point is `x,y,z`, each number as `std::from_chars` reads
it, and finite. Points are separated by spaces, tabs, newlines or `;`. The
argument's points come first, then the file's. Every map gets the same
points.

`zoneAt` is `[{point, where, zone, zoneActor, waterZone, painZone,
damagePerSec}]`, one per point, in that order.

- `point` is `[x, y, z]`, as read.
- `where` is `zone`, `outside` or `unknown`, from `umap::zoneNumberAt`.
  `outside` is the BSP descent ending at zone 0 on a map that has rooms.
  `unknown` is every other failed lookup.
- `zone` is the zone index where `where` is `zone`, else `null`.
- `zoneActor` is as in `playerStarts`.
- `waterZone`, `painZone` and `damagePerSec` are the baker's own resolution
  (`ubake::buildZones`): `bWaterZone`, `bPainZone` and `DamagePerSec`, from
  the zone actor, else the LevelInfo, each through its class defaults. A
  negative `damagePerSec` heals. All three are `null` where `zone` is.

`zoneAt` is `null`, with `zoneAtError` a string, when the level's Model does
not read, its zones do not build, or its actors do not build.

### 4.7g `embedded`

Added by `UTA-0522`, under `--embedded` only, after `zoneAt`. It answers
UT_MonsterHunt's question of which placed monsters the engine reads as stuck
in the level, from the file alone.

`embedded` is `[{export, name, class, family, location, drawScale,
classDrawScale, collisionRadius, collisionHeight, centreSolid, floorGap,
embedded, depth, ceilingGap, edgeFloorGaps, wallDistance, zone, waterZone,
floorHit, rotation, classChain, physics, bStatic, bPushable, bHidden, bCollideWorld, base,
drawType, meshBottom, meshRadius, meshTop}]`, one per placed actor of the three families, in
export order. `UTA-0666` added the keys from `physics` on.

- `family` is `monster` (`UnrealShare.ScriptedPawn`), `inventory`
  (`Engine.Inventory`) or `decoration` (`Engine.Decoration`), by the class or
  its ancestry.
- `drawScale` is the actor's, through its class defaults; `classDrawScale` is
  the class default alone. Either is `null` where nothing sets it.
- `collisionRadius` and `collisionHeight` are the cylinder tested: the
  actor's, through its class defaults. A monster's are its own only where
  the map sets its `bGameRelevant` True, else its class defaults, as
  MonsterHunt's `IsRelevant` resets them in play (UTA-0524). Either is then
  scaled by `drawScale` over `classDrawScale`, as `ScriptedPawn`'s
  `PreBeginPlay` scales them.
- `centreSolid` says the centre is in solid.
- `floorGap` is from the centre straight down to the first solid, within
  10000. It is 0 where the centre is solid, and `null` where nothing is below.
- `embedded` is `MHStuckMonsters`' test with a slack of 3.5 where it writes 4:
  `floorGap` under `collisionHeight` - 3.5. The slack is the one that matched
  the engine's readings (`tools/ut-dump/Embedded.h`). A cylinder clipping a
  wall is not embedded by it.
- `depth` is the shortest push, up, down or along one of eight level
  directions, that leaves the cylinder in empty space. The cylinder tested is
  1 smaller on every side. The push steps by 1 to 32, then by 4; it is 0
  where the cylinder is free, and `null` where no push up to 512 frees it.
- `ceilingGap` is from the centre straight up to the first solid, within
  10000: 0 where the centre is solid, `null` where nothing is above.
- `edgeFloorGaps` is eight `floorGap`s, each read from a point on the
  cylinder's edge at the centre's height, 45 degrees apart from +X towards
  +Y. One is 0 where its point is solid, `null` where nothing is below it.
- `wallDistance` is the shortest distance from the centre to solid along
  those eight directions, within 1024: 0 where the centre is solid, `null`
  where none is in reach.
- The tree is the level's collision (`ubake::buildCollision`); movers and
  blocking actors are not in it.
- `zone` is as in `playerStarts`, `null` where the actor stores no
  `Location` or lands in no zone. `UTA-0669` added it.
- `waterZone` is as in `playerStarts`: whether that zone is water, `null`
  where `zone` is. `UTA-0677` added it and `floorHit`.
- `floorHit` is what the look straight down from the centre meets first,
  within 10000: `{kind, actor, gap}`. `kind` is `level` (the tree above,
  `actor` `null`, `gap` the `floorGap`), `mover` (a polygon of the mover's
  own `Polys` at the pose the map stores, `ubake::poseOf`) or `nonSolid` (a
  drawn polygon of a non-solid brush in the level's BSP). Invisible polygons
  are skipped, and so is one facing down unless it is two-sided: a body
  inside a bush does not rest on its underside. Polygons, not collision, because a
  mover's floor can be a sheet with no solid behind it (MH-Vale_Evelyn's
  Mover20). `actor` names the mover or brush as the map spells it. On a tie
  the level wins. It is `null` where nothing is below, or the actor stores
  no finite `Location`. A mover whose Model or `Polys` do not read is not
  looked at.
- An actor with no stored `Location`, or no finite positive size, has
  `centreSolid`, `floorGap`, `embedded`, `depth`, `ceilingGap`,
  `edgeFloorGaps` and `wallDistance` all `null`.
- `rotation` is the actor's `Rotation` through its class defaults, `[pitch,
  yaw, roll]` as stored, unnormalised; `null` where nothing sets it.
- `classChain` is the actor's class path and then each ancestor's, nearest
  first, folded, as the baker records them (`ubundle::ActorClass`). A class
  that did not resolve has itself alone.
- `physics` and `drawType` are the actor's `Physics` and `DrawType` bytes,
  as numbers. `bStatic`, `bPushable`, `bHidden` and `bCollideWorld` are
  booleans. Each comes through the class defaults, and is `null` where
  nothing sets it.
- `base` is the name, as the map spells it, of the object the actor's own
  `Base` names. It is `null` where the actor stores no `Base` or a None one.
- `meshBottom` is a number: how far above the actor's `Location` (below,
  where negative) its mesh's lowest vertex sits. Each vertex of the frame the
  actor draws is taken less the LodMesh's `Origin`, times its `Scale` and
  the actor's `DrawScale`, and turned by its `RotOrigin`
  (`ubake::MeshBottoms`, the placement `ubake/Props.cpp` bakes a prop by).
  The lowest z of these, plus `PrePivot.z`, is the value. The actor's own
  `Rotation` is not applied. `DrawScale` and `PrePivot` come through the
  class defaults, as the bake reads them. Each mesh is read once per run,
  its failure too, so a library's stock meshes cost one read each.
- `meshRadius` is how wide the actor is drawn, beside `collisionRadius`:
  the farthest of the same vertices from the `Location` in plan, by x and y
  alone, `PrePivot`'s x and y added. `UTA-0681` added it.
- `meshTop` is how far the highest of the same vertices sits above the
  `Location`, `PrePivot`'s z added; negative where it is below. `UTA-0689`
  added it.
- `meshBottom`, `meshRadius` and `meshTop` are `null`, with `meshBottomError` a string after them, where
  nothing sets `DrawType`, it is not Mesh (2), the `Mesh` is None, its
  package is not in the install or does not open, or the mesh does not read
  or has no frame. `meshBottomError` is present only then.

`embedded` is `null`, with `embeddedError` a string, when the level's Model
does not read, its zones or collision do not build, or its actors do not
build.

### 4.7h `lights`

Added by `UTA-0669`, under `--lights` only, after `embedded`. It lists the
lights UT_MonsterHunt's dark-areas check sums at each spot.

`lights` is `[{export, name, class, location, rotation, lightType,
lightEffect, lightBrightness, lightHue, lightSaturation, lightRadius,
lightCone, bSpecialLit, bInitiallyOn, zone}]`, one per level actor the baker
reads as a light, in export order: one whose `LightType`, through its class
defaults, is not 0 (`ubake::lightOf`).

- Every value but `bInitiallyOn` and `zone` is `lightOf`'s. A byte or flag
  nothing sets is 0 or `false`, Actor.uc's default. `location` is `[x, y,
  z]`, a part that is not finite written as 0. `rotation` is `[pitch, yaw,
  roll]`, integers, `[0, 0, 0]` where nothing sets it.
- `bInitiallyOn` is a boolean for an actor of `Engine.TriggerLight` or a
  class descending from it: its `bInitiallyOn` through its class defaults,
  `false` where nothing sets it. It is `null` for any other light.
- `zone` is as in `playerStarts`, at `location`.

`lights` is `null`, with `lightsError` a string, when the level's Model does
not read, its zones do not build, or its actors do not build.

### 4.7i `lightAt`

Added by `UTA-0670`, under `--light-at-file` only, after `lights`. It gives
UT_MonsterHunt's dark-areas check the light at each point, with walls
counted. It is `{shadowTest, points}`.

- `shadowTest` is `"bsp"`: a light is blocked only by the level's
  collision (`ubake::buildCollision`). Translucent surfaces, movers and
  props block nothing, so behind them a point reads brighter than the bake.
- `points` is `[{point, solid, rgb, sum}]`, one per point, in file order.
  `point` is `[x, y, z]` as read.
- `solid` is `true` where the point is in solid, and `null` where it is
  not finite; `rgb` and `sum` are then `null`.
- Otherwise `rgb` is `[r, g, b]`, the sum of `ubake::lightAt` over the
  lights, and `sum` is r + g + b. A light counts where the baker pairs it with
  a surface (`ubundle::litDirectly`) and it is not `bSpecialLit`. It carries
  the level's brightness, as in the bake. It is taken at incidence 1, since a
  point in the air has no surface, and left out where the collision lies
  between the point and where it is lit from (`ubake::litFrom`).
- A light inside solid is blocked from every point.

`lightAt` is `null`, with `lightAtError` a string, when the level's Model
does not read, its collision does not build, or its actors do not build.

### 4.8 Counting what was dropped

Scope decision 5's rule, applied:

| What is dropped | Where it is counted |
|---|---|
| A package that does not open | its own element, `ok: false` |
| A reach-spec endpoint that resolves to no node | `nav.discardedEndpoints` |
| An actor or prototype whose class family cannot be sorted into the monster rule | `monsters.unresolvedActors` |
| An actor whose class chain does not reach the root | **`level.chainsUnresolved`** (new) |
| An actor whose property block does not read | `level.propertiesUnread` (UTA-0224); `wiring` is still built (UTA-0244) |

**`level.chainsUnresolved`** counts the level's actors, each export once,
whose class chain does not end at the root. An actor with no class does not
count: it has no chain to cut short, and `wiring.actors` reports it with an
empty chain ending `root` (UTA-0172).
It is present without any flag, because the actors it counts are exactly the
ones the navigation graph silently leaves out. It equals
`wiring.chainsUnresolved` wherever both are emitted: same population, same
test.

**Not counted, and why:**

- A directory entry that is not a regular file. It is not a package, and a
  subdirectory is not walked (§ 4.1).
- A `--system` package that does not open. The resolver then answers "absent"
  for it, so every actor whose chain runs through it lands in
  `chainsUnresolved`. The count is per actor, not per package. That is the
  unit a consumer can act on.

### 4.9 Versioning

`schema` is an integer. It changes when a key is removed, renamed or retyped,
or when a key's meaning changes. Adding a key does not change it. A consumer
must ignore keys it does not know.

**Every key addition updates § 4 in the same change.** The key-set test
(INV-4) fails until it does. That test is what stops scope decision 2
decaying.

### 4.10 Consumers

Every UT_MonsterHunt reader also reads `schema`, `file` and `ok`. Listed by
them on 2026-09-25, checked by them against § 4 and UTA-0172 § 4.3 to § 4.4.

| Consumer | Reads | Why it matters |
|---|---|---|
| `analysis/exitsurvey.py` (GAME-0032) | `wiring.chainsUnresolved`; `wiring.actors`' `index`, `class`, `classChain`, `chainEnd`, `tag`, `events` (`OutEvents` as an index-to-name object) and `bInitiallyActive`, with `null` read as unknown | The exit survey. UTA-0172 contracts these fields |
| GAME-0124, the second reader (`analysis/mapcheck/facts.py`, `walking_adjacency`) | `edgeList`'s `from`, `to`, `reachFlags`, `collisionRadius`, `collisionHeight`, `distance`, `pruned`; `nodeList`'s `name`, `class` | It reads the file by a route other than the engine's. A change here breaks the only independent check on a path build |
| GAME-0160, the route check's placement (`analysis/mapcheck/facts.py`, `placed()`) | `exits`' `class` (compared case-insensitively) and `location`; `nodeList`'s `location`, `paths` and `upstreamPaths` | It places nav points and the exit without a T3D export. The UTA-0189 and UTA-0198 cases in `tests/unit/DumpCliTest.cpp` assert these fields' exact text, so a rename or drop fails them (UTA-0214) |
| GAME-0208, the waypoints check | `waypoints`' `class`, `name`, `position` and `location` | It finds a gap or repeat in a map's waypoint numbers. The UTA-0332 case in `tests/unit/DumpCliTest.cpp` asserts these fields' exact text |
| GAME-0207 | `playerStarts`' `name`, `class`, `location`, `zone`, `zoneActor` and `waterZone`; `playerStartsError` | It needs the BSP zone each PlayerStart lands in (UTA-0335) |
| GAME-0032, the vote list's map size | `slot` in `playerStarts`, `exits` and `brushes`' three arrays | "First" PlayerStart and exit are taken in slot order, as its T3D exports gave them (UTA-0481) |
| GAME-0284, the swim chains | `zoneAt`'s `point`, `where`, `zone`, `waterZone` and `painZone` | It lays swimming paths where ut-paths' walk stops at water (UTA-0497) |
| GAME-0063, the route check | `exits`' `collisionRadius` and `collisionHeight` | A reached node inside the exit's cylinder counts as a route (UTA-0483) |
| GAME-0372, the dark-areas check (`analysis/mapcheck/checks/dark.py`) | `lights`' `location`, `rotation`, `lightType`, `lightEffect`, `lightBrightness`, `lightRadius`, `lightCone` and `bSpecialLit`; `lighting.levelBrightness` and `lighting.zones`; `zone` on `nodeList` and `embedded` rows | It sums each light at each spot over the zone's ambient (UTA-0669) |
| GAME-0372, the dark-areas check | `lightAt`'s `shadowTest`, `solid`, `rgb` and `sum` | The light at a spot with walls counted (UTA-0670) |
| UT_MonsterHunt's floating check | `embedded`'s `edgeFloorGaps`, `ceilingGap`, `wallDistance`, `rotation` and `classChain` | It finds props left floating over a ledge (UTA-0671) |
| GAME-0210 | `wiring.actors`' `liftTag`, and `mover`'s `numKeys`, `basePos` and `keyPos` | It needs each lift's tag and its mover's keyframes (UTA-0336) |
| Map Repair's warp zone check; GAME-0120 | `wiring.actors`' `warpZone` and `teleporter` | It finds warp zones with nothing on the other side, and teleporters switched off (UTA-0509) |
| GAME-0301, Map Repair's `flicker` check | `surfaces.nodePolygons`' `node`, `surface` and `vertices` (a `null` vertex skips the node), joined to `surfaces.list`' `index`, `texture`, `polyFlags`, `brush` and `normal` | It finds coplanar, overlapping faces that may fight to be drawn (UTA-0523) |
| GAME-0303, Map Repair's monsters check | `embedded`' `name`, `class`, `family`, `location`, `drawScale`, `classDrawScale`, `embedded` and `depth`; `embedded` itself is checked for `null` | It finds placed monsters stuck in the level from the file alone (UTA-0522) |
| GAME-0371, Map Repair's sunk check | `embedded`' `physics`, `bStatic`, `bPushable`, `bHidden`, `bCollideWorld`, `base`, `drawType` and `meshBottom`, with `null` read as no reading | It finds props stored sunk into the floor or floating, from the file alone (UTA-0666) |
| Map Repair's floating check | `embedded`' `waterZone` and `floorHit` | It stops calling a prop floating that sits in water, on a mover or on a non-solid brush (UTA-0677) |
| UT_MonsterHunt's floating check | `embedded`' `meshRadius` | It sizes a prop by how wide it is drawn, not by its collision cylinder (UTA-0681) |
| UT_MonsterHunt's floating check | `embedded`' `meshTop` | It tells whether a prop's drawn top reaches the bottom of the one above it (UTA-0689) |
| GAME-0375, Map Repair's blockers check | `brushes.blockers`' `bCollideActors` | It skips blockers that collide with no actor, which block nothing (UTA-0678) |
| `analysis/mapcheck` checks | `nodeList`'s `name`, `class`; `edgeList`'s `from`, `to`, `reachFlags`, `collisionRadius`, `collisionHeight` (the route check); `classCounts` (paths, starts); `importedPackages` (load) | Per-map checks |
| `analysis/pathtriage.py` | `nav.nodes`, `nav.edges`, `nav.nodesWithNoExit`; `classCounts`; `wiring.dangling` | Path triage |
| `analysis/pathverify.py` | `classCounts`; `level.actors`; `nav.nodes`, `nav.edges`, `nav.nodesWithNoExit` | Path verification |
| `analysis/build_votedata.py` | `monsters.placedPawns`, `monsters.capacity`; `classCounts` | Map-vote data, monster totals (UTA-0173) |

A consumer is added to this table when it tells us what it reads.

## 5. Invariants

- **INV-1** — The document form is `{"schema": 1, "packages": [...]}`. The
  `--ndjson` form is the line `{"schema":1}`, then one line per package, each
  equal to the document form's element with layout removed.
  *Test:* `tests/unit/DumpCliTest.cpp`, the existing UTA-0145 case. It runs
  both forms over a directory holding a map, an empty file and a garbage
  file.
  *Breaks when:* the header is dropped or moved, a package spans two lines,
  or a line differs from its document element.

- **INV-2** — `packages[]` is in ascending path order whatever the argument
  order, and each element's `file` is the path it was read from.
  *Test:* `tests/unit/DumpCliTest.cpp`: name `B.unr` and `A.unr` as separate
  arguments, in that order. `packages[0].file` ends `A.unr` and
  `packages[1].file` ends `B.unr`.
  *Breaks when:* argument order is emitted, or `file` is dropped or
  canonicalised.

- **INV-3** — A package that does not open carries exactly `file`, `ok:
  false` and `error`. The run goes on to the next package and exits 0.
  *Test:* `tests/unit/DumpCliTest.cpp`: over an empty file, a garbage file and
  a map, the first two carry exactly those three keys, with the two `error`
  strings § 4.4 gives, and the map is still dumped.
  *Breaks when:* a failure aborts the run, exits non-zero, or leaks any other
  key.

- **INV-4** — An opened package's top-level key set is exactly § 4.4's, in
  each of its four cases: a non-map, a map, a map with `--nav-graph`,
  `--wiring-graph` and `--surface-list`, a map with `--lighting`, which
  adds `lighting`, and a map with `--lights`, which adds `lights`, and a map with
  `--light-at-file`, which adds `lightAt`. `level`, `surfaces`, `nav`, `wiring` and `lighting` carry
  exactly § 4.5 to § 4.7d's keys.
  *Test:* `tests/unit/DumpCliTest.cpp`, with a small key reader local to the
  test that lists an object's keys at one depth. It runs over a fixture System
  package and a fixture map, and compares each key set with a literal list.
  *Breaks when:* a key is added, removed or renamed without the list changing
  — which is the point. The list is § 4 restated as code, so one cannot
  change without the other.

- **INV-5** — `classCounts` counts every export under its class name, a
  null class counting under `None`, and its values sum to `exports`.
  *Test:* `tests/unit/DumpCliTest.cpp`: a fixture map carrying a non-actor
  export beside its actors. Sum the values and compare with `exports`, and
  find the non-actor's class among the keys.
  *Breaks when:* only Level actors are counted, which misses the non-actor,
  or null-class exports are dropped, which breaks the sum.

- **INV-6** — `importedPackages` is the distinct outermost package names,
  ascending.
  *Test:* `tests/unit/DumpCliTest.cpp`: a fixture map importing a class from
  `Engine` and a texture `Pkg.Group.Tex`. The array holds `Engine` and `Pkg`,
  once each, in that order, and not `Group`.
  *Breaks when:* one outer link is walked, which yields `Group`; names
  repeat; or the order follows the import table.

- **INV-7** — Every `edgeList` element's `from` and `to` index this object's
  `nodeList`. Each element carries exactly § 4.6's keys.
  *Test:* `tests/unit/DumpCliTest.cpp`: the existing UTA-0136 cases, plus a
  key-set check on one `nodeList` and one `edgeList` element through INV-4's
  reader.
  *Breaks when:* an edge carries export indices instead of positions, or one
  of GAME-0124's fields is renamed or dropped.

- **INV-8** — `level.chainsUnresolved` counts the level's actors, each export
  once, whose class chain does not reach the root, and equals
  `wiring.chainsUnresolved` under `--wiring-graph`.
  *Test:* `tests/unit/DumpCliTest.cpp`: a fixture map with an actor whose
  class lives in a package the fixture System lacks, named in two Level
  slots, and an actor with no class. Against the same map without those two,
  `level.chainsUnresolved` rises by exactly 1, without any flag. Under
  `--wiring-graph` it equals `wiring.chainsUnresolved`.
  *Breaks when:* the key is emitted only under a flag; a resolved actor is
  counted, which the equality catches; a doubly-slotted actor is counted
  twice; or a classless actor is counted.

## 6. Failure modes

- **A file that is not a package.** INV-3. A directory of maps holding a
  stray text file costs one `ok: false` element, not the run.
- **No `--system` packages.** A stderr warning. Every actor whose chain leaves
  the map is then unresolved, and `level.chainsUnresolved` says how many.
- **A Level export that does not read.** `level: null` plus `levelError`, and
  nothing after it. The package's other keys stand.
- **A navigation or wiring graph that does not build.** That key is `null`.
  The package's other keys stand.

## 7. Tests

`tests/unit/DumpCliTest.cpp` carries INV-1, INV-2, INV-3, INV-4, INV-5,
INV-6, INV-7 and INV-8, driving `runCli` over
synthetic packages built by `tests/support/UnrealPackageBuilder.cpp`, as the
file already does. INV-1 and INV-7 extend existing cases. The rest are new.
No new test binary and no JSON library: INV-4's key reader is local to the
test and reads keys at one depth.

## 8. Alternatives considered (and rejected)

- **Pin only the consumer's narrow set** (their § 1). Rejected under scope
  decision 2: `file` is the identity and was left out, and `surfaces`,
  `monsters` and the credits are read today with no contract.
- **Emit `packages[]` in argument order** (UTA-0203's first option).
  Rejected: two runs naming the same files in different orders would produce
  different documents. And with `file` present, order carries no information
  a consumer needs.
- **Bump `schema` on every added key.** Rejected: every consumer's version
  check would then fail on a change that cannot break it. It also rewrites
  history, since `schema` stayed 1 through five additions.
- **Separate actors from other exports in `classCounts`** (their open
  question 4). Rejected under scope decision 7: it changes an existing key's
  meaning, which would bump `schema`, to answer a question `wiring.actors`
  already answers.
- **Count unopened `--system` packages instead of unresolved actors.**
  Rejected in § 4.8: a package count says something failed, not what it cost.
  The per-actor count is what a consumer can act on, and it covers every
  cause at once.

## 9. Out of scope

- `wiring.actors` and `wiring.chainsUnresolved`: UTA-0172.
- A human-readable mode. There is no reader for one.
- The consumer's open questions 1 and 2, about a residue against T3D exports
  and four maps with empty path graphs. They are questions about `upkg`'s
  reading, not about this shape.

## 10. What checks this

| Rule | Checked by |
|---|---|
| INV-1 to INV-8 | `tests/unit/DumpCliTest.cpp`, a unit test on every CI leg |
| § 4.9: a key change updates § 4 | **Partial:** INV-4 fails on an unlisted key, so the test list must change. Nothing checks that § 4's prose changes with it |
| § 4.9: `schema` is bumped when a meaning changes | **nothing**. A changed meaning with an unchanged key set passes every test |
| § 4.10: the consumer table is complete | **nothing**. It is complete only as far as consumers tell us |

## 11. Cross-doc impact

- **UTA-0172 § 11 and § 9** say UTA-0012 has no spec. They become stale when
  this is accepted and gain a pointer here.
- **UTA-0203** closes with this document and INV-2.
- **UT_MonsterHunt's `docs/ut-dump-output-shape.md`** stops being the only
  description. They decide what to do with it. We tell them where this lives.
- **`ut-dump --help`** gains one sentence saying `packages` is in path order
  and to key on `file`.
- **`CHANGELOG.md`**: an entry for `level.chainsUnresolved`.

## 12. Cold-eyes loop log

`docs/reviews/UTA-0012-ut-dump-output-shape-loop-log.md`. Empty: no review
loop has run, by the user's decision recorded in the Status line.

## 13. Resource cost

`level.chainsUnresolved` needs each actor class's chain walked to the root
without any flag. `writeMonsters` already resolves each distinct class once
per map and records whether its chain completed (`ActorKind::resolved`), so
the count can reuse that cache and add no walk.

Measured 2026-09-25: the no-flag `--ndjson` run over the install's `Maps/`,
old binary and new, alternated twice. Old 265 s and 305 s, new 198 s and
290 s, with other work on the machine. So no growth is visible above the
noise. Across every package the two outputs differ only by
`level.chainsUnresolved`.

## 14. Open questions

1. ~~**Does the consumer accept contracting every key?**~~ **Resolved
   2026-09-25: yes.** UT_MonsterHunt raised no objection to scope decisions 1
   to 5, and extended § 4.10.
2. ~~**Do they want `level.chainsUnresolved`?**~~ **Resolved 2026-09-25:
   keep it, always on**, by UT_MonsterHunt, because it names the loss without
   a flag. `monsters.unresolvedActors` is a different count: `writeMonsters`
   skips an unresolved ScriptedPawn and adds a factory's unresolved
   prototype. Measured 2026-09-25 with `ut-dump --wiring-graph --ndjson` over
   the install's `Maps/`, reading `wiring.chainsUnresolved`: four maps are
   non-zero. On MH-SPNaliRescue the unresolved actors are stock items —
   `Barrel`, `Health`, `NaliFruit`, `Clip` — whose classes the resolver
   cannot find. That map is one of the consumer's four empty path graphs, so
   the count finds a real silent loss on its first run (ROADMAP UTA-0206).
