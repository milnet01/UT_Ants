# UTA-0156 — zone ambient light

**Status:** shipped 0.1.0 (2026-09-15). No review unless the user asks, by standing instruction.
**Kind:** fix.
**Source:** ROADMAP UTA-0156 (user-request-2026-09-14).

**Layman:** each area of a map gets the background light its author set for
it, so dark corners are as bright as in the original game.

## 1. Goal

A bake writes each zone's `AmbientBrightness`, `AmbientHue` and
`AmbientSaturation` into a new `ZONE` section, and tags every drawn vertex with
its zone. The renderer adds that zone's ambient light to every lit surface, so
a map whose author set ambient light draws as its author lit it.

**Amended by `UTA-0292` (2026-10-08):** the renderer no longer adds it.
Bounced light and sky light take its place
(`docs/specs/UTA-0112-baked-light-probes.md` § 4.12). The bake still writes
the three ambient bytes, and every other use of `ZONE` stands.

## 2. Problem

1. `ZoneInfo`'s three ambient properties are in no bundle section.
   `docs/specs/UTA-0014-vulkan-draw-path.md` § 2 consequence 2 records it, and
   its § Out of scope defers them. The renderer may not read a package, so it
   has nothing to apply.
2. Most maps set them. `ut-ants-uta0156/ambient-census/` runs `ubake::buildActors`
   over every map in the reference install and resolves the three properties on
   each actor descending from `ZoneInfo` (`build/ambient-census <install>`, output
   in `census.txt`). About half the maps set a non-zero `AmbientBrightness` on
   at least one zone, always on the actor itself.
3. UE1 applies ambient per zone, and a zone with no `ZoneInfo` uses the level's
   `LevelInfo`. `ULevel::GetZoneActor` in the 469 SDK's `Engine/Inc/UnLevel.h`
   returns `Model->Zones[iZone].ZoneActor`, else `GetLevelInfo()`.
   SurrealEngine's `LightmapBuilder::SetAmbientLight` seeds every lightmap texel
   with that actor's ambient colour before adding the lights, and its own
   comment marks the scale as unverified.
4. Baked probes cannot carry it alone. `shaders/probes.glsl::indirectAt` gives
   zero where no corner of the lattice cell has a probe, so ambient put only in
   probes would leave those cells dark.

## 3. Scope decisions (agreed with the user)

- **Cheapest method that still looks modern, first iteration** — the user,
  2026-09-14. So ambient is a flat term per zone, with no bounce.
- **How it looks is decided by measurement, never by asking the user to
  compare** — the user's standing instruction. § 7's measurement is where.
- **Zone ambient stays in UTA-0156 rather than being split** — this spec's
  call, from § 2 consequence 2.
- **The bundle carries UT99's bytes and the renderer converts them** — this
  spec's call. UTA-0014 § 3 decision 5 writes the light model once, in GLSL,
  and `LITE` already carries a light's bytes the same way.

## 4. Design

### 4.1 The `ZONE` section — `ubundle`

```cpp
namespace uta::ubundle {

inline constexpr std::uint32_t FORMAT_VERSION = 11; // 11 since UTA-0156
inline constexpr std::size_t ZONE_LIMIT = 64;       ///< umap::ZONE_CEILING

/// One zone's ambient light, as its ZoneInfo (or the LevelInfo) sets it.
struct ZoneAmbient {
    std::uint8_t brightness = 0;
    std::uint8_t hue = 0;
    std::uint8_t saturation = 0;
};

struct Bundle {
    // ... every existing member, unchanged, then:
    /// Index i is the source Model's zone i -- UTA-0156.
    std::optional<std::vector<ZoneAmbient>> zones;
};

}  // namespace uta::ubundle
```

On the wire: a `u32` count, then each entry's `brightness`, `hue` and
`saturation` as `u8`. `write` emits `ZONE` after `LPRB`, extending the fixed
order `ubundle::write` documents. The codec lives in a new
`src/ubundle/ZoneSection.cpp`, declared in `Sections.h`.

**Validation**, `MalformedData` on `read` and `InvalidArgument` on `write`: a
count of `0`, or above `ZONE_LIMIT`.

**Amended by `UTA-0276`, recording what was built.** Each entry ends, after
`UTA-0015`'s fog byte, with `panSpeed`: the zone's `TexUPanSpeed` and
`TexVPanSpeed` as two `f32`. They resolve as § 4.3 resolves the ambient,
else `1`, Engine.u's `ZoneInfo` default; a NaN or infinity bakes as `1`.
`read` and `write` refuse a speed that is not finite. The renderer multiplies
each panning batch's rate (`UTA-0109` § 4.3) by the camera's zone's speeds,
because the original pans by the viewer's zone (measured, `UTA-0276`).

**Amended by `UTA-0215`, recording what was built.** After the pan speeds,
each entry carries `water` as a `u8` (`bWaterZone`), then `viewFog` as three
`f32` and `viewFlash` as one (`ViewFlash`'s X). They resolve as § 4.3
resolves the ambient, else `0`; a part that is not finite bakes as `0`. An
entry is 29 bytes. `read` and `write` refuse a `water` byte above `1`, and a
fog or flash that is not finite. `UTA-0215` § 4 owns what the renderer does
with them.

**Amended by `UTA-0493`, recording what was built.** After `viewFlash`, each
entry carries `pain` as a `u8` (`bPainZone`) and `damagePerSec` as an `i32`
(`DamagePerSec`, below 0 heals). They resolve as § 4.3 resolves the ambient,
else `0`. An entry is 34 bytes. `read` and `write` refuse a `pain` byte above
`1`. `UTA-0493` § 4.5 owns what the game does with them.

**Amended by `UTA-0684`, recording what was built.** After `damagePerSec`,
each entry carries `gravity` and `velocity` as three `f32` each
(`ZoneGravity`, `ZoneVelocity`), then `groundFriction`, `fluidFriction` and
`terminalVelocity` as one `f32` each. They resolve as § 4.3 resolves the
ambient, else ZoneInfo's own defaults: (0, 0, −950), none, 8, 1.2 and 2500.
A number that is not finite bakes as its default, and a vector's part that
is not as `0`. An entry is 70 bytes.
`read` and `write` refuse one that is not finite. `UTA-0017` § 4.10 owns
what movement does with them.

### 4.2 A vertex's zone — `ubundle`

```cpp
struct GeometryVertex {
    // ... position, normal, u, v, unchanged, then:
    std::uint8_t zone = 0;                  ///< an index into ZONE
    std::array<std::uint8_t, 3> reserved{}; ///< always zero
};
```

`reserved` makes the padding explicit, so the vertex bytes the renderer uploads
and hashes are defined. On the wire a vertex is UTA-0109 § 4.2's fields, then
`zone` as one `u8`; `reserved` is not written and reads as zero.

**Validation**, same codes, over the level's `Geometry` and every
`MoverShape::geometry`:

- a vertex `zone` not below `zones->size()` when `ZONE` is present;
- a non-zero vertex `zone` when `ZONE` is absent;
- on `write` only, a non-zero `reserved` byte.

### 4.3 The bake — `ubake`

A new `src/ubake/Zones.{h,cpp}`:

```cpp
namespace uta::ubake {

/// One entry per zone of `model`, and one when it has none.
[[nodiscard]] std::vector<ubundle::ZoneAmbient> buildZones(const upkg::Model& model,
                                                          const ubundle::Placements& placements);

}  // namespace uta::ubake
```

**An entry's actor.** Zone `i`'s `zoneActor`, when it is an export reference
naming a placement's `exportIndex`. Otherwise the level's `LevelInfo`: the
lowest-`exportIndex` placement whose class path is `engine.levelinfo` or whose
ancestry contains it. With neither, the entry is zero. A model with no zones
gets one entry, taken from the `LevelInfo`.

**An entry's values.** `ambientbrightness`, `ambienthue` and
`ambientsaturation`, each resolved as a byte by `detail::resolvedRecord`: the
actor's own record, else its class's default, else `0`.

**Where it runs.** `bake` calls it after step 5's `buildActors`, and writes the
result as `Bundle::zones`.

**A level vertex's zone.** `buildGeometry` gains the zone count and gives every
vertex of node `n` the value `n.iZone[1]` — the zone on the plane's front, the
side the surface faces (`umap::RoomMap::Node`'s convention) — or `0` where that
is not below the count. Where that is `0`, the bake's call takes the zone
`ubundle::zoneAt` finds in front of the polygon's centroid instead (UTA-0390).
It steps out along the normal 1, 2, 4 units and on to `ZONE_SEARCH_REACH`, and
keeps the first zone found, else `0`. TheBoat's bow draws a node with zone `0`
on both sides, which the outdoor haze then skipped.

**A mover vertex's zone.** `bake`'s step 9 gives every vertex of a
`MoverShape` the `zoneIndex` of the room `umap::roomAt` finds at its placed
`location`, or `0` where it finds `NO_ROOM` or the index is not below the count.

`ubake` static-asserts `ubundle::ZONE_LIMIT == umap::ZONE_CEILING`.
`BAKER_REVISION` becomes `14`.

### 4.4 The renderer — `urender`

`ShaderTypes.h` and `types.glsl` gain:

```cpp
enum Binding : std::uint32_t {
    // ... FRAME through SHADOW_FACES, unchanged, then:
    ZONES = 10,
    SHADOW_ATLAS = 11,
    TEXTURES = 12, ///< last: it is the variable-count binding
};

struct Zone {                   // std430, 16 bytes, offsets asserted
    std::uint32_t brightness;   // 0
    std::uint32_t hue;          // 4
    std::uint32_t saturation;   // 8
    std::uint32_t reserved;     // 12; UTA-0089 § 4.1 names it `sky`
};
```

- **Upload.** One `Zone` per `ZONE` entry. A bundle without `ZONE` uploads one
  zero entry, so binding `10` is never empty. `ZONES` sits with the other
  storage buffers, which `Pipelines::create` lays out as one run from `FRAME`.
- **Vertex input.** The scene pipeline gains attribute `3`, `R8_UINT`, at
  `offsetof(GeometryVertex, zone)`. `scene.vert` passes it to `scene.frag` as a
  `flat` `uint`.
- **The ambient term**, in `shaders/light.glsl` beside `lightAt`:

  ```glsl
  const float AMBIENT_SCALE = 2.5; // set by § 7's measurement

  vec3 zoneAmbient(Zone zone) {
      return lightColour(zone.hue, zone.saturation)
           * (float(zone.brightness) / 255.0 * AMBIENT_SCALE);
  }
  ```

  It is UTA-0112 § 4.3's colour and intensity with no falloff, incidence, spot,
  shadow or flicker. UTA-0165 later made that intensity FGetHSV's curve rather
  than `brightness / 255`, and refitted `AMBIENT_SCALE` to `1.5`; UTA-0187 and
  UTA-0192 refitted it again. `light.glsl` holds the current value.
- **Withdrawn by `UTA-0292`:** the ambient term and `AMBIENT_SCALE` leave
  `light.glsl` and `scene.frag`, and nothing reads the three ambient fields.
  `Zone` keeps them, so the layout and binding below do not change. Measured
  against a path-traced reference, the flat term added 0.34 to 1.6 times the
  true light on most DM-ArcaneTemple views (`UTA-0292`'s body).
- **Shading.** A lit surface shows `base × (g × (direct + indirect + ambient))^p`,
  UTA-0112 § 4.9's display-value combine since UTA-0187, `g` and `p` being
  `LIGHT_GAIN` and `DISPLAY_LIGHT_POWER`; `ambient` is `0` since `UTA-0292`. A `PF_Unlit` or
  `PF_FakeBackdrop` surface is unchanged.

The shadow pipeline does not read `zone`.

### 4.5 The level's brightness — added by UTA-0165

**Why.** UT99 multiplies every light's colour by the level's
`LevelInfo.Brightness`. `FLightInfo::ComputeFromActor` in the 469 Linux
`Render.so` scales the colour at `FLightInfo + 0x90` by the float at
`Level + 0x5a0`; that this float is `Brightness` is read from its use, not from
a property table. `Engine.u` defaults it to `1`. DM-Deck16][ sets `0.8` and
DM-Fetid `1.4`, and ignoring it left DM-Fetid about half as bright as the
original. The evidence is UTA-0165's roadmap body and
`ut-ants-uta0156/fitgains165.py`.

**The bundle.** A `LITE` record gains `levelBrightness` as `f32` after
`stripTo`: **73 bytes, fixed**. `read` and `write` refuse a value that is NaN,
infinite or below zero. `FORMAT_VERSION` becomes `13`.

**The bake.** `levelBrightnessOf(placements)` in `src/ubake/Zones.cpp` finds
the `LevelInfo` as `buildZones` does and takes its `brightness` float record,
else its class's default, else `1`. A NaN or infinity becomes `1` and a negative
value `0`, so a map never reaches `LITE`'s refusal. `bake` writes the result on
every light before the probes are gathered, so the probes and `LITE` see the
same light.

**The light model.** `ubake::lightAt` and `light.glsl`'s `lightAt` multiply the
intensity by `levelBrightness`, for every effect. The fog's in-scattering calls
`lightAt`, so it scales too. Zone ambient does not: the engine computes it
outside `ComputeFromActor`. The flashlight is ours rather than the level's and
carries `1`.

**The point falloff stayed SurrealEngine's here, by measurement; UTA-0187
later took UT99's** (UTA-0112 § 4.3). The same reading
found UT99's own point falloff. `spatial_None` writes
`shadow × (h / R) × LightSqrt[v²]`, where `LightSqrt` is `(1 + 2v³ − 3v²) / v`
and `h` is the light's distance from the surface's plane, so UT99's shape is
incidence × `(1 + 2v³ − 3v²)` with no `/ v`. Put into `lightAt` it matched the
original worse: with fog zeroed over DM-Deck16][, AS-Frigate and DM-Fetid,
pooled block RMS `37.5` against `36.6`, and own exposures `5.30`, `7.35` and
`7.82` against `5.26`, `5.68` and `5.80`. Two ways of adding the light in UT99's
lightmap units rather than linear light scored worse still, `40.8` and
`41.9` at best. So this item left UTA-0112 § 4.3's falloff unchanged; the
evidence is `ut-ants-uta0156/variants165.py` and UTA-0165's roadmap body.
The measurement held only while light met texture linearly: UTA-0187's
display-value combine made UT99's shape the better fit.

## 5. Invariants

- **INV-1** — `ZONE` round-trips entries with § 4.1's bytes, and refuses a
  count of `0` and of `65` on both `read` and `write`.
  *Test:* `tests/unit/BundleZonesTest.cpp`, new.
  *Breaks when:* the three bytes are written in another order; either count is
  accepted.

- **INV-2** — a vertex's `zone` round-trips in `GEOM` and in a `MOVR` shape.
  `read` and `write` refuse a zone equal to the `ZONE` count, a non-zero zone
  with `ZONE` absent, and, on `write`, a non-zero `reserved` byte.
  *Test:* `tests/unit/BundleGeometryTest.cpp` and
  `tests/unit/BundleMoversTest.cpp`, extended.
  *Breaks when:* the mover geometry is not checked; the bound is `ZONE_LIMIT`
  rather than the section's count.

- **INV-3** — `buildZones` over a Model with three zones: zone 1 names a
  `ZoneInfo` placement setting `AmbientBrightness` `40`; zone 2 names a
  placement setting nothing, whose class default brightness is `7`; zone 0
  names no actor, and the `LevelInfo` sets `90`. The entries' brightness is
  `90`, `40` and `7`. With the `LevelInfo` removed, entry 0 is zero; a Model
  with no zones gives one entry of `90`.
  *Test:* `tests/unit/BakeZonesTest.cpp`, new.
  *Breaks when:* a null `zoneActor` gives zero instead of the `LevelInfo`'s
  value; class defaults are ignored; entries shift by one.

- **INV-4** — `buildGeometry` gives the vertices of a node whose `iZone` is
  `{2, 3}` zone `3`, and those of a node whose `iZone[1]` is not below the
  zone count zone `0`.
  *Test:* `tests/unit/BakeGeometryTest.cpp`, extended.
  *Breaks when:* `iZone[0]` is used, or an out-of-range zone is written.

- **INV-5** — a mover placed inside a room gets that room's `zoneIndex` on
  every vertex; one placed where `roomAt` finds `NO_ROOM` gets `0`.
  *Test:* `tests/unit/BakeMoversTest.cpp`, extended.
  *Breaks when:* the mover's pivot-space origin is looked up instead of its
  placed `location`.

- **INV-6** — with no lights and no probes, a lit surface of base colour white
  in a zone of brightness `40`, hue `0` and saturation `255` draws
  `(AMBIENT_SCALE × B(40) / B(255))^p` linear under `linearOutput`, with
  § 4.4's `p` and UTA-0112 § 4.3's `B`. At brightness `0` it
  draws `0`. A `PF_Unlit` surface in the same zone draws its base colour.
  *Test:* `tests/device/RenderLightingTest.cpp`, a new case.
  *Breaks when:* ambient is not added; it is added to an unlit surface; the
  vertex attribute or binding `10` is miswired, so every surface reads zone 0.
  **Withdrawn by `UTA-0292`;** INV-14 replaces it.

- **INV-7** — `gpu::Zone`'s offsets and the `Binding` numbers match
  `types.glsl` and `scene_bindings.glsl`.
  *Test:* the `static_assert`s in `src/urender/ShaderTypes.h`, which
  UTA-0014 INV-9 already holds for every shared struct.
  *Breaks when:* a field or binding moves in one file only.

- **INV-8** — the golden bake is re-recorded under `BAKER_REVISION` `14`.
  *Test:* `tests/unit/BakeGoldenTest.cpp`.
  *Breaks when:* what the baker writes changes with no bump, or the bump lands
  without re-recording.

- **INV-9** — § 4.5: a `LITE` record round-trips `levelBrightness` bit for bit,
  and `read` and `write` refuse NaN, infinity and `-0.5`.
  *Test:* `tests/unit/BundleActorsTest.cpp`, extended.
  *Breaks when:* the field is left off either end; a bad value is accepted.

- **INV-10** — § 4.5: `levelBrightnessOf` is the `LevelInfo`'s own record,
  else its class's default, else `1`, and `1` with no `LevelInfo`. A record of
  another kind is passed over. NaN and infinity give `1`, and `-2` gives `0`.
  *Test:* `tests/unit/BakeZonesTest.cpp`, extended.
  *Breaks when:* the record is not read; a bad value passes through.

- **INV-11** — § 4.5: `lightAt` at `levelBrightness` `1.4` is `1.4` times its
  value at `1`, for a point, a cylinder and a non-incidence light. The shading
  pass matches `ubake::lightAt` at level brightness `1`, `0.8` and `1.4`.
  *Test:* `tests/unit/BakeLightModelTest.cpp`, extended;
  `tests/device/RenderLightParityTest.cpp`, extended.
  *Breaks when:* either copy drops the factor; the upload does not copy the
  field.

- **INV-12** — § 4.5: baking DM-Deck16][ from the reference install writes
  `levelBrightness` `0.8` on every light.
  *Test:* `tests/real/RealBakeTest.cpp`, extended; real-asset tier only.
  *Breaks when:* `bake` does not write the value onto the lights.

- **INV-13** — § 4.1's pan speeds. `ZONE`'s speeds round-trip through their
  bits and a speed that is not finite is refused both ways. `buildZones` gives
  a zone its actor's speed, else its class's, else `1`. A panning batch's
  texture moves by its rate times the CAMERA's zone's speed: at a rate of
  `0.25` and a speed of `2`, a point a quarter across shows at second `1`
  what lay three quarters across. *Added by UTA-0276.*
  *Test:* `tests/unit/BundleZonesTest.cpp`, `tests/unit/BakeZonesTest.cpp`,
  and `tests/device/RenderSurfaceFlagsTest.cpp`'s pan case.
  *Breaks when:* the speeds are not written or not checked; a speed defaults
  to `0`; the renderer drops the camera's speed, or uses the surface's zone.

- **INV-14** — with no lights and no probes, a lit surface of base colour
  white in a zone of brightness `40`, hue `0` and saturation `255` draws `0`
  under `linearOutput`. A `PF_Unlit` surface in the same zone draws its base
  colour. *Added by UTA-0292.*
  *Test:* `tests/device/RenderLightingTest.cpp`, INV-6's case changed.
  *Breaks when:* the ambient term is left in the shader.

## 6. Failure modes

- **A node's front side is not its surface's side** on some map. Its surface
  takes the zone behind it. § 7's probe measures this before the code.
- **A mover that travels between zones** keeps its starting zone's ambient.
  Accepted for the first iteration.
- **`AMBIENT_SCALE` is wrong.** Zones with ambient draw uniformly too bright or
  too dark. § 7's measurement sets it.
- **A `zoneActor` naming an actor that is not a `ZoneInfo`** has its values
  read anyway, as `GetZoneActor` would.
- **Meshes drawn later** (UTA-0159) get no ambient from this item.
- **A bundle from before this item** is refused by its format version (§ 13).

## 7. Tests

All carry the `unit` label but INV-6, which carries `device`.

- INV-1 — `tests/unit/BundleZonesTest.cpp`, new.
- INV-2 — `tests/unit/BundleGeometryTest.cpp` and
  `tests/unit/BundleMoversTest.cpp`, extended.
- INV-3 — `tests/unit/BakeZonesTest.cpp`, new.
- INV-4 — `tests/unit/BakeGeometryTest.cpp`, extended.
- INV-5 — `tests/unit/BakeMoversTest.cpp`, extended.
- INV-6 — withdrawn by UTA-0292.
- INV-14 — `tests/device/RenderLightingTest.cpp`, INV-6's case changed.
- INV-7 — `src/urender/ShaderTypes.h`'s `static_assert`s.
- INV-8 — `tests/unit/BakeGoldenTest.cpp`, re-recorded.
- INV-9 — `tests/unit/BundleActorsTest.cpp`, extended.
- INV-10 — `tests/unit/BakeZonesTest.cpp`, extended.
- INV-11 — `tests/unit/BakeLightModelTest.cpp` and
  `tests/device/RenderLightParityTest.cpp`, extended.
- INV-12 — `tests/real/RealBakeTest.cpp`, extended.
- INV-13 — `tests/unit/BundleZonesTest.cpp`, `tests/unit/BakeZonesTest.cpp` and
  `tests/device/RenderSurfaceFlagsTest.cpp`, extended (UTA-0276).

Each extended test is seen to fail against the code before this item. For
INV-9 to INV-12 that was done by breaking each part of § 4.5 alone and
confirming its test failed.

**Before the code: probe the front-side rule.** A scratch program beside
`ut-ants-uta0156/ambient-census/` compares, for every drawn node of every map
in the reference install, `iZone[1]` against the zone `roomAt` finds one unit
in front of the polygon's centroid along its surface normal. Where they
disagree on more than a stray node per map, § 4.3 switches to that descent and
this spec is amended first.

**Measurement, not asserted.** After the code lands:

1. Capture AS-Frigate with `ut-ants-uta0156/capture-original.sh`. Its
   `LevelInfo` sets ambient, per `census.txt`.
2. Bake it, and run `ut-ants-uta0156/compare.py` against those frames.
3. Sweep `AMBIENT_SCALE` shader-only, with `EXPOSURE` held. Keep `1.0` unless
   another value lowers the block RMS.
4. Re-run DM-Deck16][. Its zones set no ambient, so its block RMS must not
   move.

## 8. Alternatives considered (and rejected)

- **Ambient in the light probes only.** Lost: § 2 consequence 4.
- **Bake each vertex's ambient as linear RGB.** Lost: `AMBIENT_SCALE` would be
  fixed at bake time, so § 7's sweep would need a bake per value.
- **Put the ambient table in `ROOM`.** Lost: `umap::RoomMap` answers which
  room a point is in, and lighting data does not belong to it.
- **Walk `ROOM`'s tree per pixel for the zone.** Lost: a tree descent per
  fragment, for a value that is fixed per surface.
- **Split `GEOM` batches by zone.** Lost: it breaks UTA-0109's batch order and
  multiplies draws.
- **Descend from each polygon's centroid at bake.** Kept in reserve: a lookup
  per node for what `iZone[1]` already states. § 7's probe decides. UTA-0390
  takes it for the nodes whose `iZone[1]` is `0` only.

## 9. Out of scope

- Ambient on meshes — tracked by UTA-0159.
- An actor's own `AmbientGlow` — deferred; not yet queued.
- Ambient light bouncing into the probes — deferred; not yet queued.
- Zone fog — tracked by UTA-0015, which renames `ZoneAmbient` to `Zone`, adds
  its fog flag at format `12`, and moves `zoneAt` to `ubundle`.
- Sky zones — tracked by UTA-0163.

## 10. What checks this

| Rule | What catches a breach |
|------|----------------------|
| INV-1 | `tests/unit/BundleZonesTest.cpp` |
| INV-2 | `tests/unit/BundleGeometryTest.cpp`, `tests/unit/BundleMoversTest.cpp` |
| INV-3 | `tests/unit/BakeZonesTest.cpp` |
| INV-4 | `tests/unit/BakeGeometryTest.cpp` |
| INV-5 | `tests/unit/BakeMoversTest.cpp` |
| INV-6 | withdrawn by UTA-0292 |
| INV-14 | `tests/device/RenderLightingTest.cpp` |
| INV-7 | `src/urender/ShaderTypes.h`'s `static_assert`s |
| INV-8 | `tests/unit/BakeGoldenTest.cpp` |
| INV-13 | `tests/unit/BundleZonesTest.cpp`, `tests/unit/BakeZonesTest.cpp`, `tests/device/RenderSurfaceFlagsTest.cpp` |
| The front-side rule holds on real maps | **nothing** — § 7's probe is run by hand, once |
| How ambient looks against the original | **nothing** — § 7's measurement is run by hand |

## 11. Cross-doc impact

- `docs/specs/UTA-0008-bundle-container-and-origin.md` — the section order.
- `docs/specs/UTA-0109-map-geometry.md` § 4.2 — the vertex record.
- `docs/specs/UTA-0014-vulkan-draw-path.md` § 2 and § Out of scope — zone
  ambient is no longer deferred; the bindings.
- `docs/specs/UTA-0112-baked-light-probes.md` § Out of scope — the same.
- `CLAUDE.md` § Where this project is — the bundle format version.
- `CHANGELOG.md`.
- § 4.5: `docs/specs/UTA-0110-lights-and-placements.md` § 4.4 and
  `docs/specs/UTA-0162-strip-lights.md` § 4.1, the `LITE` record size;
  `docs/specs/UTA-0112-baked-light-probes.md` § 4.3, the falloff's provenance.

## 12. Cold-eyes loop log

Rows live in `../reviews/UTA-0156-zone-ambient-light-loop-log.md`.

## 13. Migration / compatibility

`FORMAT_VERSION` becomes `11`. `ubundle::read` refuses any other version, so
every map baked before this item must be baked again.

§ 4.5 makes it `13`, with the same consequence.
