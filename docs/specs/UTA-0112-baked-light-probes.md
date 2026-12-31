# UTA-0112 — `ubake`: bake the level's bounced light into light probes

**Status:** accepted (2026-09-11), at the review's cap.
**Kind:** implement.
**Source:** ROADMAP UTA-0112 (split out of UTA-0011 by the user, 2026-09-10).

**Blocked by:** UTA-0011, shipped.  **Pairs with:** UTA-0014, which draws with
§ 4.3's light model and § 4.9's formula.

**Layman:** Work out ahead of time how light bounces off each level's walls and
floors, and store it at points spread through the level, so rooms and players
are lit softly and not just by their lamps.

## 1. Goal

A bake writes a new section, `LPRB`. It holds light probes: points on a lattice
near the level's surfaces. Each stores the light reaching it after one bounce
off the level (three since `UTA-0254`, § 4.7 step 7), as six colours, one per axis direction — an ambient cube. The
renderer lights walls and moving bodies from them, with no second texture
coordinate set. This spec also fixes the light model the bake and the renderer
share: how a light's UT99 numbers become light at a point.

## 2. Problem

1. **The bundle carries no baked light.** `ubundle::Bundle` holds rooms, two
   graphs, textures, materials, geometry, placements, lights, movers and
   collision. ADR-0002 lists baked indirect light among what a bundle carries.
   `docs/design.md` § The stack, and what it rules out, says the visual target
   is reached with shadow maps, baked indirect light and volumetrics, with ray
   tracing never required. The rays § 4.7 casts are the baker's
   own arithmetic on the CPU, at bake time; no graphics card traces them.
2. **UTA-0014 draws direct light only.** Its body: the level's light actors
   *"become real dynamic lights with shadow maps"*. Light bouncing off a wall
   reaches nothing unless it is baked.
3. **No light model exists.** UTA-0110 § 3 decision 1 keeps each light's UT99
   numbers in `LITE` and leaves turning them into colour to UTA-0014. A bake of
   bounced light needs that conversion now. The bake and the renderer must use
   the same one, or bounced light will not match direct light.
4. **No published source holds UT99's own model.** What § 4.3 takes from it
   was read from the game's binaries later (UTA-0165, UTA-0187). The public UT 432
   source, <https://github.com/FaultyRAM/Ut99PubSrc>, has no `Render`
   directory, and its `Engine/Src` holds no files:
   `gh api "repos/FaultyRAM/Ut99PubSrc/git/trees/HEAD?recursive=1" --jq '.tree[].path' | grep -c '^Engine/Src/'`
   → `0`. Surreal's headers (<https://github.com/stephank/surreal>) declare
   `FGetHSV` in `Engine/Inc/UnTex.h` without its body. They do define
   `AActor::WorldLightRadius` in `Engine/Inc/AActor.h`: `25 * (LightRadius + 1)`.
   `gh search code FGetHSV` finds a body in a copy of Unreal Tournament 4's
   engine source, `FLinearColor::FGetHSV` in
   `Engine/Source/Runtime/Core/Private/Math/Color.cpp`, and in a repository
   that is not an Epic release. The first is Unreal Engine 4's code, not
   UT99's. This spec draws on neither.
5. **UTA-0109 left this item a coordinate set to decide.** Its § 8: *"UTA-0112
   has not chosen how it bakes"*.
6. **A lattice over the level's box does not scale.** UTA-0098 measured
   CTF-Face's box as mostly sky, and umap's lattice over it was refused.

## 3. Scope decisions (agreed with the user)

The user asked me to use my own judgement while they were away (2026-09-11).
Every decision below is therefore mine and open to their review; § 15 names the
ones most worth it.

1. **Probes storing an ambient cube, not light maps.** A probe lights a wall
   and a moving body alike, and needs no second coordinate set. Valve's Source
   engine lit moving models this way: Mitchell, McTaggart and Green, *Shading in
   Valve's Source Engine*, SIGGRAPH 2006,
   <https://advances.realtimerendering.com/s2006/Mitchell-ShadingInValvesSourceEngine.pdf>.
   The cost is detail: baked light varies no faster than the probe spacing.
2. **One bounce, from static lights.** A probe stores the direct light of the
   level's static lights, reflected once by the surfaces it sees. Direct light
   stays UTA-0014's, drawn every frame with shadow maps.
   **Amended by `UTA-0254`** (user, 2026-10-17): a probe holds
   `PROBE_BOUNCES` bounces, the later ones read from the probes themselves
   (§ 4.7 step 7).
3. **The light model is this spec's own** (§ 4.3), because UT99's is in no
   source this spec draws on (§ 2 item 4). UTA-0014 draws direct light with it.
   `LITE` keeps UT99's numbers, as UTA-0110 decided. What changes is that a
   change to the model re-bakes every map, since the bounce was computed with
   it. `BAKER_REVISION` records that.
4. **Probes are seeded from the surfaces, not from the level's box**, so a box
   that is mostly sky costs nothing (§ 2 item 6). Sky surfaces seed nothing.
5. **Empty space is the level's collision tree**, UTA-0111 § 4.5's rule.
   `isEmpty` already implemented it in `tools/ut-paths/Trace.cpp`, so that code
   moved into `ubake` rather than being written twice (§ 4.10). It now lives
   in `src/uworld/CollisionQuery.cpp`.
6. **Rays meet the surfaces the renderer draws — `GEOM` — not the collision
   tree.** `GEOM` names each surface's material, which gives bounced light its
   colour. It is also what UTA-0014's shadow maps will be drawn from.
   Translucent and modulated surfaces let light through.
7. **A probe stores linear light as 32-bit floats**, in § 4.3's units. A
   tighter encoding is the renderer's to choose when it loads them.
8. **A surface's colour for the bounce is the linear mean of its material's
   base level.** **Amended by `UTA-0292`:** times `REFLECTANCE_SCALE`, capped
   (§ 4.12 item 1).
9. **The lattice spacing is 128 units and a probe casts 162 rays.** Neither is
   measured; § 15.
10. **The bake computes its own sine**, as a fixed polynomial (§ 4.3). A
    spotlight's direction needs one. `docs/design.md` § What every part does
    the same way keeps the platform maths library out of the baker. UTA-0052
    § 15 records the reading this spec follows: `sqrt` is correctly rounded by
    IEEE 754 and is used, while `sin` is in the family that differs between
    libraries and is not.

## 4. Design

### 4.1 The files

| File | What |
|---|---|
| `src/ubundle/Bundle.h`, `Sections.h`, new `LightProbeSection.cpp` | § 4.2's types, `ID_LPRB`, its reader and writer |
| new `src/ubake/CollisionQuery.h`, `.cpp` | moved from `tools/ut-paths/Trace.h` and `.cpp` — § 4.10 |
| new `src/ubake/LightModel.h`, `.cpp` | § 4.3 |
| new `src/ubake/SurfaceRays.h`, `.cpp` | § 4.7's rays against `GEOM` |
| new `src/ubake/LightProbes.h`, `.cpp` | § 4.4 to § 4.7 |
| `src/ubake/Bake.cpp` | § 4.5's colour, § 4.8's step |
| `src/ubake/Name.h` | `BAKER_REVISION` becomes `6` |
| `tools/ut-paths/Trace.h`, `.cpp` | reduced to § 4.10's forwarding |

### 4.2 The `LPRB` section

```cpp
namespace uta::ubundle {

inline constexpr std::uint32_t FORMAT_VERSION = 8;  // 8 since UTA-0112

/// One probe: a lattice point, and the light reaching it from each axis.
struct LightProbe {
    std::array<std::int32_t, 3> cell{};          ///< x, y, z; the probe is at cell * spacing
    std::array<std::array<float, 3>, 6> cube{};  ///< linear RGB, faces +X, -X, +Y, -Y, +Z, -Z
};

struct LightProbes {
    std::uint32_t spacing = 0;                    ///< UT units between lattice points
    std::vector<LightProbe> probes;               ///< strictly ascending by z, then y, then x
};

struct Bundle {
    // ... the existing members, then:
    std::optional<LightProbes> lightProbes;
};

}  // namespace uta::ubundle
```

**Face `k` is gathered from rays cast toward axis `a_k`, and lights a surface
whose normal is `a_k`.** So `cube[5]`, −Z, is the light rays cast downward
find, and it lights a ceiling.

**`LPRB`** is the bytes `L`, `P`, `R`, `B`. Its payload is `spacing` as `u32`,
then `vector<LightProbe>`. A `LightProbe` is `cell` as three `i32`, then `cube`
as eighteen `f32`, face by face, red, green and blue within each face: 84
bytes, fixed. UTA-0256 § 4.2 appends the added-lamp cubes, UTA-0338
§ 4.2 each probe's `sunSeen`, and UTA-0387 § 4.2 each probe's `skySeen`.

**Validation**, `MalformedData` on `read` and `InvalidArgument` on `write`:

- `spacing` is not zero;
- the probes are strictly ascending by `cell[2]`, then `cell[1]`, then
  `cell[0]`;
- every `cube` value is finite and not below zero.

**`write` emits it last**: `ROOM`, `NAVG`, `WIRG`, `TEXS`, `MATS`, `GEOM`,
`PLAC`, `LITE`, `MOVR`, `COLL`, `LPRB`. **`FORMAT_VERSION` becomes `8`.**

### 4.3 The light model

```cpp
namespace uta::ubake {

struct Rgb {
    double r = 0, g = 0, b = 0;
};

[[nodiscard]] Rgb lightColour(std::uint8_t hue, std::uint8_t saturation) noexcept;
[[nodiscard]] double lightIntensity(std::uint8_t brightness) noexcept;
[[nodiscard]] double lightRadius(std::uint8_t radius) noexcept;
[[nodiscard]] double falloff(double distance, double radius) noexcept;
/// `angle` in UT units, 65536 to a turn. These three are defined in the
/// header, so INV-4 can evaluate them at compile time.
[[nodiscard]] constexpr double sineOf(std::int32_t angle) noexcept;
[[nodiscard]] constexpr double cosineOf(std::int32_t angle) noexcept;
/// A light's pointing direction from its pitch, yaw and roll.
[[nodiscard]] constexpr Vec3 directionOf(const std::array<std::int32_t, 3>& rotation) noexcept;
/// The light `light` puts on a surface at `x` with unit normal `n`, with no
/// shadow test.
[[nodiscard]] Rgb lightAt(const ubundle::Light& light, const Vec3& x, const Vec3& n) noexcept;
/// An 8-bit sRGB value, decoded to linear.
[[nodiscard]] double linearOf(std::uint8_t srgb) noexcept;

}  // namespace uta::ubake
```

`Vec3` is § 4.10's.

- **Colour and intensity are UT99's `FGetHSV`** (UTA-0165, 2026-09-15). The
  469 Linux `Engine.so` defines it and `Render.so` calls it from
  `FLightManager::SetupForSurf` and `FAtlasManager::BuildStaticLights`; the
  disassembly and its decoded constants are in `ut-ants-uta0156/fgethsv.txt`.
  It replaced a six-sector wheel and a linear `brightness / 255`, which drew
  dim lights far darker than the original game.
- **Colour.** For `hue` `H`: below 86, `((85 − H) / 85, H / 85, 0)`; below
  171, `(0, (170 − H) / 85, (H − 85) / 85)`; otherwise
  `((H − 170) / 85, 0, (255 − H) / 84)`. With `w = saturation / 255`, each
  channel is `pure + w × (1 − pure)`. So saturation 255 is white at every
  hue, which makes `Light.uc`'s default `LightSaturation=255` a white light.
- **Intensity** is `B(brightness) / B(255)`, where with `b = V × 1.4 / 255`,
  `B(V) = clamp(b × 0.7 / (0.01 + √b), 0, 1)`. Dividing by `B(255)` keeps the
  units below; the engine's own scale is absorbed by UTA-0014's exposure.
- **Level brightness.** The intensity is multiplied by the light's
  `levelBrightness`, the level's `LevelInfo.Brightness`, as UT99 multiplies
  every light's colour by it (UTA-0156 § 4.5, built by UTA-0165).
- **Radius.** `R = 25 × (radius + 1)`, `AActor::WorldLightRadius`.
- **Falloff.** With `v = d / R` for a distance `d` below `R`:
  `1 + 2v³ − 3v²`, with no division by `v` and no cap; `1` at the light; `0`
  at `R` and beyond. This is UT99's own shape, as `Render.so`'s
  `spatial_None` applies it (UTA-0187). It replaced SurrealEngine's
  `min(1, (1 + 2v³ − 3v²) / v)`, taken on 2026-09-14 (UTA-0156), which had
  replaced `(1 − (d / R)²)²`. **It is right only with UTA-0187's display-value
  combine** (§ 4.9): while light met texture linearly, UTA-0156 § 4.5 measured
  this shape worse than SurrealEngine's.
- **Two effects reshape it**, both only inside `R` and both with no incidence
  or spot factor (UTA-0156, from the same source). `LE_Cylinder` (17) is
  `max(0, 1 − (dx² + dy²) / R²)`, the horizontal distance alone, times a
  fade: with `t = clamp((R − d) / (0.1 × R), 0, 1)`, the fade is
  `t² × (3 − 2t)`. So a cylinder light draws no hard edge at its sphere. The
  width `0.1` is the widest whose block-RMS fit against the original game's
  frames on DM-Deck16][ was no worse than none (UTA-0156).
  `LE_NonIncidence` (13) is `max(0, 1 − d / R)`. **The bound at `R` is the
  map's own**: DM-Deck16]['s per-surface light lists (each lightmap's
  `iLightActors` run into `Model::lights`) attach its cylinder lights to 1539
  surfaces, 2 of them wholly outside the sphere by bounding box, and leave
  them off 4419 surfaces inside the horizontal radius but outside the sphere.
- **Incidence.** `max(0, n · l)`, with `l` the unit vector from `x` to the
  light.
- **Spot**, when `effect` is `LE_Spotlight` (12) or `LE_StaticSpot` (8). With
  `c = 1 − cone / 256`, the factor is `clamp((dir · (−l) − c) / (1 − c), 0,
  1)`, and `0` when `cone` is `0`. `dir` is `directionOf(rotation)`:
  `(cos p × cos y, cos p × sin y, sin p)` for pitch `p` and yaw `y`. That is
  UTA-0119 § 4.5's `Y · P · R` applied to +X, so roll does not move it. The
  engine's own is `FRotator::Vector` in the public source's `Core/Inc/UnMath.h`.
  **Every other effect is baked as `LE_None`.**
- **A light at the point.** When `d` is `0`, the incidence and spot factors are
  `1`.
- **A strip light.** A strip leader is evaluated from its segment's nearest
  point, and an absorbed light puts nothing. `docs/specs/UTA-0162-strip-lights.md`
  § 4.3 owns the rule.
- **`lightAt`** is colour × intensity × level brightness × falloff × incidence
  × spot, channel by channel.
- **Sine and cosine.** `sineOf` reduces its angle with integer arithmetic to
  the first eighth of a turn. There it evaluates fixed polynomials by Horner's
  rule, using only addition and multiplication. `cosineOf(a)` is
  `sineOf(a + 16384)`.
- **sRGB.** `linearOf` is a table of 256 literals generated offline from IEC
  61966-2-1's decoding: with `c = srgb / 255`, `c / 12.92` at or below
  `0.04045`, else `((c + 0.055) / 1.055)^2.4`.

**Units.** A surface of reflectance 1 facing a white light of brightness 255,
at the light, shows `1.0`. Exposure and tone mapping are UTA-0014's.

### 4.4 Which lights bake

```cpp
namespace uta::ubake {

/// The lights of `lights` that bake, in the order given.
[[nodiscard]] std::vector<ubundle::Light> bakedLights(const std::vector<ubundle::Light>& lights,
                                                      const ubundle::Placements& placements);

}  // namespace uta::ubake
```

A light bakes when all of these hold:

- its `type` is not `LT_BackdropLight` (6). `LITE` holds no `LT_None` light,
  since UTA-0110 § 4.6 leaves those out;
- `specialLit` is false. Such a light lights only `PF_SpecialLit` surfaces;
- **its resolved `bStatic` is true.** It is read with
  `ubake::detail::resolvedRecord`, over its placement's properties and then
  its class's defaults, as UTA-0110 § 4.6 resolves a light's fields. It is
  false when neither sets it. `Light.uc` sets `bStatic=True`, and
  `TriggerLight.uc` sets `bStatic=False`, so a light a script switches has no
  bounce. Both scripts: <https://github.com/Slipyx/UT99/tree/master/Engine>.

A light whose `exportIndex` has no placement does not bake. A pulsing,
flickering or strobing type bakes at its stored brightness.

### 4.5 A surface's colour

```cpp
namespace uta::ubake {

inline constexpr double DEFAULT_ALBEDO = 0.5;

/// The linear mean of an RGBA image's pixels whose alpha is not 0.
[[nodiscard]] std::optional<Rgb> meanAlbedo(const umat::Image& rgba) noexcept;

using AlbedoLookup = std::function<Rgb(std::string_view materialId)>;

}  // namespace uta::ubake
```

**`meanAlbedo`** sums `linearOf` of each channel over every pixel whose alpha is
not `0`, in row-major order, in double, and divides by their number. It is
empty when no pixel qualifies.

**`makeVariant` computes it** from the RGBA base level it hands to
`umat::generate`, and `bakeMaterials` keeps it by material id. A batch whose
`material` is empty, and a material whose `meanAlbedo` was empty, take
`DEFAULT_ALBEDO` on each channel.

### 4.6 Placing the probes

The spacing `S` is `128`.

1. **Each triangle of `GEOM` whose batch's `polyFlags` lack `PF_FakeBackdrop`
   (`0x80`)** gives a box: the minimum and maximum of its three positions, in
   double, grown by `S` on every side.
2. **Every lattice point `(i × S, j × S, k × S)` inside a box**, bounds
   included, and within `S` of its triangle's plane, is a candidate. The
   distance is `|n · (p − v0)|`, with `v0` the triangle's first position and
   `n` its first vertex's normal, normalised.
   **Where the level places a navigation point, a candidate also lies inside
   the reach** (UTA-0212, the user's decision of 2026-09-26): the box around
   the `Location` of every placed actor whose class is
   `Engine.NavigationPoint` or descends from it, grown by `32768` on every
   side, bounds included. The margin covers
   skyboxes: over 64 sampled maps, a lit surface lay at most 29,408 units
   past the navigation points' box. A map wrapping its level in a 500,000-unit
   floor no longer seeds probes across all of it.
   A level with no navigation point reaches its Model's own bounding box,
   grown by `S` (UTA-0375, the user's decision of 2026-10-16). A box the
   Model marks invalid, or one not finite, gives no reach. Every box is also
   clipped to `262144` from the origin on each axis, so the walk stays
   finite at any coordinate the baker accepts. A triangle with a coordinate
   that is not finite seeds nothing. More than `PROBE_CELL_LIMIT` different
   candidates refuse the bake with `MalformedData` (UTA-0694).
3. **A candidate is a probe when `isEmpty` accepts it** against `COLL`'s level
   tree.
4. **The probes are ordered by `k`, then `j`, then `i`**, each once.

### 4.7 Gathering a probe's light

```cpp
namespace uta::ubake {

class SurfaceRays {
public:
    explicit SurfaceRays(const ubundle::Geometry& geometry);

    struct Hit {
        std::size_t triangle = 0;  ///< its first index's position in `indices`, over 3
        double t = 0;              ///< along the direction
    };

    /// The nearest occluder a ray from `origin` along `direction` meets at t > 0.
    [[nodiscard]] std::optional<Hit> first(const Vec3& origin, const Vec3& direction) const;
    /// Whether an occluder crosses the segment from `a` to `b` strictly between them.
    [[nodiscard]] bool blocked(const Vec3& a, const Vec3& b) const;
};

/// The ray directions, in the order below.
[[nodiscard]] const std::vector<Vec3>& directions();

/// The six faces from one radiance per direction, in `directions()`' order.
[[nodiscard]] std::array<Rgb, 6> cubeOf(std::span<const Rgb> radiance);

/// The six faces of one probe at `p`, by the rules below.
[[nodiscard]] std::array<Rgb, 6> gatherProbe(const Vec3& p, const SurfaceRays& rays,
                                             const ubundle::Geometry& geometry,
                                             const std::vector<ubundle::Light>& lights,
                                             const AlbedoLookup& albedo);

/// Every probe of the level, with § 4.6's spacing.
[[nodiscard]] Result<ubundle::LightProbes> bakeLightProbes(
    const ubundle::Geometry& geometry, const ubundle::CollisionTree& level,
    const std::vector<ubundle::Light>& lights, const AlbedoLookup& albedo, JobSystem& jobs);

}  // namespace uta::ubake
```

**An occluder** is a triangle whose batch's `polyFlags` lack `PF_Translucent`
(`0x04`), `PF_NotSolid` (`0x08`) and `PF_Modulated` (`0x40`). `PF_NotSolid`
joined by measurement against UT99's own lightmaps (`UTA-0168`), which let
light through a non-solid brush and not through a `PF_Unlit` surface. A ray meets a triangle as Möller and
Trumbore compute it, in double, from either side. Two hits at the same `t` go
to the lower triangle number, so the answer does not depend on how
`SurfaceRays` indexes the triangles.

**The directions** are the vertices of an icosahedron with each edge split at
its midpoint twice. The icosahedron's vertices are the cyclic permutations of
`(0, ±1, ±φ)`, `φ = (1 + √5) / 2`. Every vertex is normalised as `v / √(v · v)`,
and a new vertex is the normalised sum of its edge's two ends. That gives 162
directions, taken in ascending order of `z`, then `y`, then `x`.

**For each direction `ω`**, the radiance `L`:

1. No `first` hit: `L = 0`.
2. `n` is the hit triangle's first vertex's normal, normalised.
3. If `ω · n ≥ 0`, the ray met the surface from behind: `n` becomes `−n` when
   the batch has `PF_TwoSided` (`0x100`), and otherwise `L = 0`.
4. A batch with `PF_FakeBackdrop`: `L = 0`. **Amended by `UTA-0292`:** the
   sky's light, § 4.12 item 2.
   **Added by `UTA-0161`, recording what was built:** a batch with `PF_Unlit`
   (`0x400000`) whose material is a liquid (it carries a `MATS` liquid look,
   `UTA-0105`): `L` is its albedo. It shows its picture at full brightness,
   unlit, and sends that on. Any other unlit batch goes on to step 5, as
   before; § 8 says why.
5. With `x = p + t × ω`, `E` is the sum over the baked lights, in their order,
   of `lightAt(light, x, n)`. A light counts `0` when
   `blocked(x + 0.5 × n, light.location)`.
6. `L` is the batch's albedo times `shownLight(E)`, channel by channel.
   **Amended by `UTA-0253`, recording what was built:** `shownLight(E)` is
   `E^p`, § 4.9's power, computed with no platform maths library
   (`src/ubake/LightModel.h`). A surface sends on the light it shows. The
   step used `E` itself, which § 4.9 then raised to `p` together with the
   albedo and the share of the view the surface fills.
   **Amended by `UTA-0161`, recording what was built:** `L` adds the
   material's mean emission, the linear mean of its emit map as `umat`
   derives it (`emissiveOf`) at the picture's own size, before any upscale.
   A material without an emit map, and a flame, add `0`.
   **Amended by `UTA-0292`:** the albedo is scaled and capped, and the
   emission scaled, by § 4.12 item 1.
7. **Added by `UTA-0254`:** later bounces. `PROBE_BOUNCES` is `3`, in
   `src/ubake/LightProbes.h`. After the first gather, each further pass
   gives every probe its first-gather cube plus `bounceProbe`'s.
   `bounceProbe` re-casts the probe's rays. A hit that step 6 would light
   sends on its scaled, capped albedo times the light the last pass's probes
   give it. That light is § 4.9's lookup, read half a spacing off the
   surface along `n`, as the renderer reads it (`UTA-0185`). A sky, step 4's
   unlit liquid, and an unlit surface met through the sky view send `0`
   here: their light is their picture, already sent. A pass reads a copy of
   the last, so no probe reads another's new value. It casts no shadow ray.
   The renderer's occlusion term (`UTA-0164`) is not applied at the hit.

**Face `k`**, with axis `a_k`, is `Σ L × max(0, ω · a_k) / Σ max(0, ω · a_k)`,
both sums taken in the directions' order. It is stored as the nearest float.

**`bakeLightProbes`** places the probes by § 4.6, then runs `gatherProbe` for
each one through `jobs.parallelFor`, then step 7's passes the same way. Each
result goes to its probe's slot, and a probe reads others only from the last
pass's copy, so the bytes do not depend on the worker count. A job that throws refuses the bake.

### 4.8 The bake's step

`detail::bake` gains a step after `COLL`:

> **11. `LPRB`** is `bakeLightProbes` over `GEOM`, `COLL`'s level tree,
> `bakedLights` of `LITE` against `PLAC`, and step 7's albedo. Its refusal
> refuses the bake, naming the map.

The budget becomes step 12. The section is always written, with a spacing of
`128`, and holds no probes where none are placed. **`BAKER_REVISION` becomes
`6`**, and UTA-0011 INV-5's golden value is recorded again under it.

### 4.9 What the renderer does with a probe — UTA-0014's contract

For a unit normal `n` and one probe's `cube`:

```
indirect(n) = n.x² × cube[n.x ≥ 0 ? +X : −X]
            + n.y² × cube[n.y ≥ 0 ? +Y : −Y]
            + n.z² × cube[n.z ≥ 0 ? +Z : −Z]
```

That is the evaluation Valve's paper gives for an ambient cube (§ 3 decision 1).
A surface of reflectance `ρ` shows `ρ × ((g × direct)^p + g^p × indirect)`
(amended by `UTA-0253`, recording what was built; it was
`ρ × (g × (direct + indirect))^p`), where
`direct` is § 4.3's `lightAt` summed over every light drawn, with its shadow
map in place of § 4.7's `blocked`. UT99 combines light and texture on display
values, so the light is raised to `p` before it meets `ρ` (UTA-0187, which
replaced this section's `ρ × (direct + indirect)`). `g` and `p` are
`LIGHT_GAIN` and `DISPLAY_LIGHT_POWER` in `src/urender/shaders/light.glsl`,
fitted against the original game's frames; `indirect` is scaled by
UTA-0164's occlusion, as `scene.frag` shows. UTA-0156's zone ambient was
added to `direct`, inside the power, until `UTA-0292` withdrew it (§ 4.12
item 3). `lightAt` is a light's steady value: how its `type` varies it
over time, and what the effects § 4.3 bakes as `LE_None` add, are UTA-0014's.
The bake uses the steady value, so bounced light does not flicker.

**UTA-0014 writes § 4.3's formulas again.** `ubake` is kept out of the runtime
targets (`docs/design.md` rule 2), so the renderer cannot call `lightAt`. A test
of UTA-0014's, which may link both, checks its lights against `ubake`'s at a
table of cases. How nearby probes are blended, and what a point with no probe
near it gets, are UTA-0014's. Nothing in this item checks this section.

### 4.10 Emptiness moves into `ubake`

**Moved again by `UTA-0158`**, unchanged but for the namespace, to
`src/uworld/CollisionQuery.h` and `.cpp`, so a runtime target can use them.
`src/ubake/CollisionQuery.h` now brings the names into `uta::ubake` with
using-declarations, and `tools/ut-paths/Trace.h` forwards from `uworld`. What
follows is what this item did.

`tools/ut-paths/Trace.h` and `.cpp` move to `src/ubake/CollisionQuery.h` and
`.cpp`, in namespace `uta::ubake`, with no change of behaviour. That covers
`Vec3`, `dot`, `length`, `isEmpty`, `Hit`, `trace` and `traceOut`.
**`horizontal` stays in `tools/ut-paths/Trace.h`**: it calls `std::hypot`,
which this spec keeps out of the baker. `tools/ut-paths/Trace.h` then brings the
moved names into `uta::paths` with using-declarations, so ut-paths' code and
tests change no line.

### 4.11 As built (2026-09-11)

- **INV-4's test case is named "intensity incidence and spot"**, with no
  comma: Catch2 reads a comma in a name as a filter separator.
- **Probes are gathered in jobs of a fixed size** (`PROBES_PER_JOB`). The
  bytes do not depend on it, which INV-10's workers case grades.
- **`SurfaceRays` widens each node's box by a hundredth of a unit**, so the
  box test's rounding can only add triangles to a test, never drop one.
- **The golden bake places probes**, so INV-10's golden half grades their
  values; § 10's partial row stands for what its fixture does not reach.
- **The real-asset case measures § 13's costs.** `RealLightProbesTest` prints
  each stock map's probes and step time. The count differs by more than two
  orders of magnitude between them, and CTF-Face has the most, which is § 15's
  spacing question.
- **Every hand mutation § 7 lists is killed by the invariant it names.** Three
  die at compile time, in INV-4's `static_assert`: flipping pitch's sign
  under GCC, and the two library sines under Clang.

### 4.12 Realistic light — amended by `UTA-0292`

The user's direction (2026-10-06): light that behaves as it does in reality
matters more than matching the original's brightness. A scratch path tracer
(`UTA-0292`'s body, 2026-10-08) scored the renderer against exact light
transport in § 4.3's model on 28 views of DM-Fetid, DM-Deck16][ and
DM-ArcaneTemple. The renderer follows the model closely; the model's bounce
is what falls short. The user chose all three changes below (2026-10-08).

1. **A surface sends on `K` times the light it shows.** `K` is
   `REFLECTANCE_SCALE`, `4`, in `src/ubake/LightProbes.h`. The mean
   `meanAlbedo` luma is `0.049`, `0.070` and `0.063` over the three maps'
   materials (the scratch baker's per-material dump, averaged), where real
   materials reflect `0.2` to `0.5`. The screen makes up for it with
   `EXPOSURE` `5.03`, but the bounce never did, so bounce was 2–5% of the
   light shown. At `K` `4` the reference gives 15–17% from the first bounce.
   So § 4.7 step 6's `L` becomes `min(K × albedo, ALBEDO_CAP) × shownLight(E)`
   plus `K` times the emission, with `ALBEDO_CAP` `0.9`, so no surface sends
   on more light than reaches it. Step 4's unlit liquid sends `K` times its
   albedo: a picture shown unlit is light the surface sends, so it scales
   like emission and is not capped.
2. **The sky lights the level.** § 4.7 step 4's `PF_FakeBackdrop` hit no
   longer gives `0`. Where the level has a sky view, a second ray leaves the
   sky view's location along `ω`. The bake takes the same view the renderer
   draws, `skyViewOf`, which moves from `urender` to `ubundle` so both share
   one copy. That ray's `L` is steps 1 to 6 at its hit, which is what the
   renderer's sky shows that way; a `PF_FakeBackdrop` hit there gives `0`.
   An unlit surface that ray meets sends its picture, as step 4's unlit
   liquid does, whether or not it is a liquid: a sky's picture is the light
   it gives (user, 2026-10-08, INV-16). Met in the level itself, § 8's
   rejection stands. With no sky view, `L` is `0` as before. The reference put sky light at 4%
   of the light on DM-ArcaneTemple, and 22% at one open view.
3. **Zone ambient no longer lights a surface.** `UTA-0156` § 4.4's ambient
   term is withdrawn from `scene.frag`. The reference found it adding 0.34 to
   1.6 times the true light on most DM-ArcaneTemple views, and all of the
   light at one pitch-dark spot. `ZONE` keeps the three ambient bytes, so
   undoing this is a shader change.

`BAKER_REVISION` becomes `45`, and `46` with INV-16; `LPRB`'s format does
not change. A room left
darker than it should be is judged per room after its map is re-baked, and
`UTA-0256` adds a lamp where one is wanted. Later bounces, worth 2–4% at
`K` `4`, are § 4.7 step 7 (`UTA-0254`).

### 4.13 A probe's reach (UTA-0397)

The blend of § 4.9 reads a cell's eight probes with no test of whether they
see the point. On TheBoat a 16-unit roof divides a sand room from the lit
hold above. The room's top 32 units lie in cells whose upper probes stand in
the hold, so its walls glowed along the top (user, 2026-10-23).

1. **The bake.** Each probe casts one ray along each axis, +X, -X, +Y, -Y,
   +Z and -Z, against GEOM. Its reach on that axis is the distance to the
   first surface, capped at the spacing. `LPRB` carries six `f32` a probe,
   after `skySeen`: none, or one per probe, each in `[0, spacing]`.
2. **The blend.** A corner probe `p` lights a point `x` only when every axis
   of `x - p` lies within that probe's reach on the side it points, plus
   `PROBE_SIGHT_SLACK`, 8 units. A corner that fails is treated as missing.
   Where every present corner fails, all present corners count, as before.
   `probes.glsl`'s `indirectAt` and `probeShareAt` apply it, and so does
   the bake's own copy of the blend in § 4.7 step 7.
3. **No reach** is the blend of § 4.9 unchanged.

Measured 2026-10-23 with `ut-ref`, the indirect term's error at the user's
TheBoat capture fell from 0.377 to 0.212. At an AS-Frigate view it rose from
0.039 to 0.047. The other views of TheBoat, AS-Frigate and
TheFortress2012Final-BP changed by under 0.1% of their mean. Five parallel
rays an axis, a quarter step apart, measured 0.287 and 0.045, and were
dropped.

The format becomes `32`, and `BAKER_REVISION` `67`.

### 4.14 Pools that hurt give light (UTA-0685)

The user asked that lava and dangerous liquids light their surroundings, and
decided (2026-12-24) that ours glow only where the map has no light of its own
near the pool. A pool's surface is nearly always `PF_NotSolid` or translucent,
which § 4.7's rays pass through, so § 4.7 step 4's unlit liquid almost never
applies to one (`ut-dump` census of 1378 maps, 2026-12-30: 510 have such
pools, and in 3 of them some pool stops a ray).

1. **The pools** are the level faces of `GEOM` whose middle has a liquid that
   hurts under it, by `ubundle::liquidUnder` and `ubundle::harmfulLiquid`.
   Left out: `PF_FakeBackdrop`, `PF_Modulated` without `PF_Translucent`, and
   a material `ubundle::namedForWater` names, since water that hurts is cold
   or deep and gives no light.
2. **The ray.** § 4.7's ray also looks for the first pool along it, on either
   side, that no occluder stands before. What the pool sends is added to `L`;
   what is behind the sheet still counts.
3. **The light on the pool**, `e`, is the luma of the baked lights at the hit,
   the sun included, each at full incidence. One counts when it reaches the
   sheet from above or from below.
4. **What it sends** is its material's mean colour times
   `min(POOL_GLOW_SCALE, POOL_GLOW_LIMIT / luma) × max(0, 1 − e / POOL_LIT)`.
   `POOL_GLOW_SCALE` is where ordinary lava reaches the limit, so a dull acid
   lights its room less than lava does.
   `POOL_GLOW_LIMIT` is `shownLight` of the median light mappers put on their
   own pools, by the same census.
5. The added-lamp layer holds no glow, as it holds no sky. `ut-ref` adds the
   same glow, from the bundle's rooms and zones.

`BAKER_REVISION` becomes `99`; the format does not change.

## 5. Invariants

- **INV-1** — `LPRB` round-trips, and `read` and `write` each refuse every
  violation § 4.2 lists: a zero spacing, two probes out of order, and a value
  that is negative or not finite.
  *Test:* `tests/unit/BundleLightProbesTest.cpp`.
  *Breaks when:* a check is dropped, or a field is written out of order.
- **INV-2** — `lightColour` follows § 4.3: at saturation 0, hue 0 is
  `(1, 0, 0)`, hue 85 is `(0, 1, 0)`, hue 170 is `(0, 0, 1)`, and hue 42 is
  `(43 / 85, 42 / 85, 0)`, whose channels sum to 1; saturation 255 is
  `(1, 1, 1)` at every hue.
  *Test:* `tests/unit/BakeLightModelTest.cpp`, "light colour".
  *Breaks when:* saturation is inverted, so 255 gives the pure colour; the
  sectors shift; or a channel peaks at 1 instead of the three summing to 1, as
  the six-sector wheel did.
- **INV-3** — `lightRadius(0)` is `25` and `lightRadius(64)` is `1625`.
  `falloff` is `1` at distance 0, `0.84375`, `0.5` and `0.15625` at a quarter,
  half and three quarters of the radius, and `0` at the radius and beyond.
  *Test:* `tests/unit/BakeLightModelTest.cpp`, "radius and falloff".
  *Breaks when:* the radius drops its `+ 1`, or the falloff is linear.
- **INV-4** — A white light of brightness 255 gives `(1, 1, 1)` at its own
  location, and of brightness 51 gives `B(51) / B(255)` on each channel, § 4.3's
  curve. `lightAt`
  gives `0` on a surface facing away from a light, and under `LE_NonIncidence`
  the same as on one facing it. A spotlight lights a point on its axis and not
  one behind it. `directionOf` gives +X at zero rotation, +Y at yaw 16384 and
  +Z at pitch 16384, whatever the roll. `sineOf`, `cosineOf` and `directionOf`
  are evaluated in a `static_assert`. At the angles the test lists, `sineOf`
  returns the bit patterns the test records, and at every angle from 0 to
  65535 it is within `1e-12` of `std::sin`.
  *Test:* `tests/unit/BakeLightModelTest.cpp`, "intensity, incidence and
  spot". The `static_assert` is what refuses the library's sine: Clang does
  not evaluate `std::sin` in a constant expression, where GCC does, as an
  extension. Both were measured with this machine's compilers; MSVC was not.
  *Breaks when:* intensity is linear in `brightness`, the incidence clamp or
  the spot test is dropped, pitch's sign flips, a polynomial term changes, or
  `sineOf` or `directionOf` calls the library's sine.
- **INV-5** — `linearOf` is within `1e-15` of IEC 61966-2-1's decoding at every
  byte. `meanAlbedo` leaves out every pixel whose alpha is `0`, and is empty
  when all are.
  *Test:* `tests/unit/BakeLightModelTest.cpp`, "sRGB";
  `tests/unit/BakeLightProbesTest.cpp`, "albedo".
  *Breaks when:* a literal is wrong, or a masked pixel is counted.
- **INV-6** — `bakedLights` keeps a static steady light. It drops a backdrop
  light, a special-lit light, a light whose class sets `bStatic` false, and a
  light whose own `bStatic` is false over a class default of true.
  *Test:* `tests/unit/BakeLightProbesTest.cpp`, "which lights bake".
  *Breaks when:* any one of § 4.4's rules is dropped, or the class default is
  read over the actor's own value.
- **INV-7** — In a box room spanning (16, 16, 16) to (400, 400, 400), with a
  sky triangle inside a second empty box far from it, the probes are exactly
  the lattice points inside the room's grown face boxes that `isEmpty`
  accepts. They are in § 4.6's order, and none is near the sky triangle. A
  level with no triangle writes a spacing of 128 and no probes. In a room
  larger than a sloped triangle's grown box, whose own faces are sky, that
  triangle seeds exactly the lattice points of its grown box within `S` of
  its plane.
  *Test:* `tests/unit/BakeLightProbesTest.cpp`, "placement". No wall or floor
  of that room lies on a lattice plane, so without § 4.6's growth there is no
  candidate at all.
  *Breaks when:* the growth is dropped, a sky triangle seeds, `isEmpty` is
  skipped, the plane cut is dropped, or the order differs.
- **INV-8** — What a ray sees. A single-sided lit surface facing away from a
  probe adds nothing, and the same surface with `PF_TwoSided` adds light. An
  opaque triangle between a light and the surface a probe sees removes that
  light, and the same triangle marked translucent does not. A lit surface with
  `PF_FakeBackdrop` adds nothing.
  *Test:* `tests/unit/BakeLightProbesTest.cpp`, "what a ray sees", through
  `gatherProbe`.
  *Breaks when:* the back-face test, the two-sided flip or the shadow test is
  dropped, a translucent triangle occludes, or a backdrop surface is counted.
- **INV-9** — The faces. A probe over a red floor, in a room with white walls
  and ceiling lit from above, has a −Z face whose red-to-green ratio exceeds
  its +Z face's. Doubling every baked light's brightness doubles every stored
  value exactly. `cubeOf` given equal radiance along every direction gives that
  radiance on every face, within `1e-12`.
  *Test:* `tests/unit/BakeLightProbesTest.cpp`, "faces". The doubling is exact
  because scaling one factor by two scales every rounded product, sum and
  quotient by two. **Amended by `UTA-0253`, recording what was built:** the
  test scales one light's intensity by a ratio `r` and checks every stored
  value scales by `r^p`, within `1e-9`, since § 4.7 step 6 stores shown light.
  *Breaks when:* the faces are swapped, the weights are not divided out, or
  step 6 stores `E` unraised.
- **INV-10** — A bake with one worker and a bake with four write identical
  `LPRB` bytes. UTA-0011 INV-5's golden bake matches on every CI leg under
  `BAKER_REVISION` `6`.
  *Test:* `tests/unit/BakeLightProbesTest.cpp`, "workers";
  `tests/unit/BakeGoldenTest.cpp`.
  *Breaks when:* probes are written in the order jobs finish, or a sum's order
  depends on a job.
- **INV-11** — The moved emptiness code behaves as it did in place.
  *Test:* `tests/unit/PathTraceTest.cpp`, unchanged, against
  `src/uworld/CollisionQuery.cpp`, where UTA-0158 moved it.
  *Breaks when:* the move changes a line of behaviour.
- **INV-12** — § 4.6 step 2's reach. `probeReachOf` spans exactly the
  navigation points' Locations, each resolved actor-first then class default,
  grown by `32768`, and is none without one; `levelReachOf` is the Model's
  valid, finite box grown by `128`. A probe never lies outside a reach or
  the `262144` limit, and the probes inside it are the unclipped bake's.
  *Test:* `tests/unit/BakeLightProbesTest.cpp`, "the probes' reach", "a
  level with no navigation point reaches its own box", and "placement"
  sections "a reach cuts the lattice", "every facing places what the whole
  box would" and "past the world limit or not finite seeds nothing".
  *Breaks when:* either clip bound is dropped, a non-navigation actor
  counts, or the margin is not applied.

- **INV-13** — A surface sends on the light it shows, lit or not. With no
  light, a floor whose material has emission `(0.4, 0.2, 0)` reaches a probe
  with red twice its green, and without its emission reaches it with nothing;
  an unlit liquid floor of albedo `(0.6, 0.2, 0)` reaches it with red three
  times its green, its emission not added; an unlit floor that is not a liquid
  reaches it with nothing. *Added by UTA-0161.*
  *Test:* `tests/unit/BakeLightProbesTest.cpp`, "what a ray sees" section
  "UTA-0161: a surface sends on the light it shows, lit or not".
  *Breaks when:* the emission is not added, or is added to an unlit liquid;
  an unlit surface that is not a liquid sends its picture, which floods a
  fullbright map's neighbours.
  **Amended by `UTA-0292`:** the ratios hold; the light sent is `K` times
  larger (INV-14).

- **INV-14** — § 4.12 item 1. With one light, a floor of albedo `0.1` sends
  on `0.4 × shownLight(E)`, and a floor of albedo `0.5` sends on
  `0.9 × shownLight(E)`. With no light, emission `e` reaches a probe as
  `4e`, and an unlit liquid of albedo `a` as `4a`, neither capped.
  *Added by UTA-0292.*
  *Test:* `tests/unit/BakeLightProbesTest.cpp`, "reflectance".
  *Breaks when:* the scale is left off, the cap is dropped, or the cap is
  applied to emission or to an unlit liquid.
- **INV-15** — § 4.12 item 2. A probe whose ray meets a `PF_FakeBackdrop`
  surface receives, along it, the light a ray from the sky view's location
  receives along the same direction: from an unlit liquid of albedo `a` in
  the sky zone, `4a`. A level with no sky view receives `0` there, and a sky
  ray that meets a `PF_FakeBackdrop` surface receives `0`.
  *Added by UTA-0292.*
  *Test:* `tests/unit/BakeLightProbesTest.cpp`, "sky light".
  *Breaks when:* the backdrop's own material is used, the sky ray starts at
  the hit rather than at the sky view, or a backdrop in the sky zone recurses.
- **INV-16** — § 4.12 item 2. An unlit surface of albedo `a` that is not a
  liquid, met by a ray sent on from the sky view, sends `4a`; met by a
  probe's own ray, it sends only what it reflects.
  *Added by UTA-0292* (user decision 2026-10-08, after `ut-ref` measured
  sky light at 0.4% of DM-ArcaneTemple's light without it).
  *Test:* `tests/unit/BakeLightProbesTest.cpp`, "sky light".
  *Breaks when:* only liquids glow through the sky, or every unlit surface
  in the level glows.
- **INV-17** — § 4.7 step 7. Where every probe holds light `c` on each
  face, a probe in a closed room of albedo `0.1` gets `0.4c` on every face
  from `bounceProbe`. With no probe near a surface, or where the surface is
  an unlit liquid, it gets `0`. A baked probe holds more than its first
  gather.
  *Added by UTA-0254.*
  *Test:* `tests/unit/BakeLightProbesTest.cpp`, "later bounces".
  *Breaks when:* the bounce skips the reflectance, a liquid reflects, or
  the bake runs no pass after the first. Reading the probes at the hit
  rather than off it is not caught: every probe here holds the same light.

- **INV-18** — § 4.13. A probe's reach stops at the first surface on each
  axis and is the spacing where none lies within it. A corner probe whose
  reach falls short of a point by more than `PROBE_SIGHT_SLACK` on any axis
  adds nothing to it, in `probes.glsl` and in `bounceProbe`, unless every
  present corner does. `LPRB` refuses a reach count that is neither none
  nor one per probe, and an axis outside `[0, spacing]`.
  *Added by UTA-0397.*
  *Test:* `tests/unit/BakeLightProbesTest.cpp`, the UTA-0397 cases and
  "later bounces"; `tests/unit/BundleLightProbesTest.cpp`, the UTA-0397
  cases; `tests/device/RenderProbeTest.cpp`, "UTA-0397: a probe lights no
  point past its reach".
  *Breaks when:* the shader or the bake ignores the reach, the all-masked
  fallback is lost, the renderer uploads no reach, or the bake writes a
  full reach everywhere.

- **INV-19** — § 4.14. A pool that hurts, with no baked light on it, sends a
  probe above it its own colour, scaled and limited. With light of
  `POOL_LIT` or more on it from either side, or in sunlight, it sends `0`.
  A liquid that does not hurt, one named for water, a wall of liquid and a
  floor under one send `0`, and so does a pool behind an occluder.
  *Added by UTA-0685.*
  *Test:* `tests/unit/BakePoolGlowTest.cpp`; `tests/unit/ReferenceTest.cpp`,
  "UTA-0685: the reference sees the pools the bake is given".
  *Breaks when:* the glow ignores the map's lights, reads them on one side
  only, or shines through a floor.

## 6. Failure modes

- **A light inside solid.** The surfaces around it block its shadow rays, so it
  adds nothing, as its direct light will reach nothing either.
- **A crack between `GEOM` triangles.** A ray through it meets nothing and adds
  `0`, so that probe's face is slightly dark.
- **A probe inside a non-solid brush**, which `isEmpty` accepts. Its rays meet
  that brush's faces from behind, which add nothing.
- **A light with no placement** does not bake (§ 4.4).
- **A very large surface** seeds probes along its whole extent. The cost
  grows with the surfaces' area, not with the level's box (§ 13).
- **A job that throws** refuses the bake.

## 7. Tests

Each test is seen to fail before the code it grades exists.

| File | Label | Locks |
|---|---|---|
| `tests/unit/BundleLightProbesTest.cpp` | `unit` | INV-1 |
| `tests/unit/BakeLightModelTest.cpp` | `unit` | INV-2, INV-3, INV-4, INV-5 |
| `tests/unit/BakeLightProbesTest.cpp` | `unit` | INV-5, INV-6, INV-7, INV-8, INV-9, INV-10, INV-12, INV-13, INV-14, INV-15, INV-16, INV-17 |
| `tests/unit/BakeGoldenTest.cpp` | `unit` | INV-10, recorded again |
| `tests/unit/PathTraceTest.cpp` | `unit` | INV-11, unchanged |
| `tests/real/RealLightProbesTest.cpp` | real tier | prints each stock map's probe count, baked light count and step time; checks every value is finite and not negative |

**A new fixture, `tests/unit/LightFixture.h` and `.cpp`,** builds `GEOM` for a
box room from its inward faces, one batch per material and flag set. It takes
the matching `COLL` tree from `PathFixture.h`'s `worldOf`, one region per box.

**Mutations by hand**, each killed by the invariant named:

- INV-1: each validation dropped, on read and on write.
- INV-2: saturation inverted; the sectors shifted by one.
- INV-3: the radius's `+ 1` dropped; a linear falloff.
- INV-4: intensity over 256; the incidence clamp dropped; `LE_NonIncidence`
  ignored; the spot test dropped; pitch's sign flipped; one polynomial term
  dropped; `sineOf`, then `directionOf`, calling `std::sin`, built with
  `clang++`.
- INV-5: one sRGB literal changed; alpha-0 pixels counted.
- INV-6: each rule dropped; the class default read first.
- INV-7: the growth dropped; the sky triangle kept as a seed; `isEmpty`
  skipped; the plane cut dropped; the probes left unsorted.
- INV-8: the back-face test dropped; `PF_TwoSided` ignored; the shadow test
  dropped; a translucent triangle occluding; a backdrop surface counted.
- INV-9: +Z and −Z swapped; the weights not divided out.

## 8. Alternatives considered (and rejected)

- **Light maps on a second coordinate set.** Finer detail, but an atlas packer,
  a texel rasteriser and a gather per texel, and moving bodies need probes all
  the same.
- **A lattice over the level's box.** UTA-0098's sky (§ 2 item 6).
- **Rays against the collision tree.** It names no material, so bounced light
  would carry no surface's colour. It also keeps surfaces the renderer does not
  draw.
- **Per-light transfer**, so a light a script switches keeps a true bounce. It
  stores a cube per light per probe.
- **Emission from `PF_Unlit` surfaces.** A map made fullbright for its look
  would flood its neighbours with light. **Narrowed by `UTA-0161`:** an unlit
  LIQUID does send on its picture (§ 4.7 step 4), since acid, waste and lava
  pools are drawn unlit to glow, and the user asked that they light what is
  near them. Every other unlit surface is still rejected for this reason.
- **Colours converted only in the renderer**, UTA-0110 § 8's choice. A bake of
  bounced light cannot wait for the renderer.
- **The platform's `sin`, under a recorded reading as UTA-0052 did for `sqrt`.**
  UTA-0052 § 15 names `sin` among the functions that differ between libraries.
- **More than one bounce, each traced as the first is.** Each costs a pass as
  large as the first. **Narrowed by `UTA-0254`:** a later bounce read from
  the probes casts no shadow ray, so it costs far less (§ 4.7 step 7).

## 9. Out of scope

- Drawing direct light, blending probes, and exposure — tracked by UTA-0014.
- ZoneInfo's `AmbientBrightness`, `AmbientHue` and `AmbientSaturation` — tracked
  by UTA-0156 (`docs/specs/UTA-0156-zone-ambient-light.md`), a UT99 number the
  renderer turns into light like any other.
- Movers in the bake, as surfaces or as shadows — deferred; not yet queued.
- Bounce from lights a script changes — deferred; not yet queued.
- Light leaking between probes through a thin wall — tracked by UTA-0014, whose
  blending decides it.

## 10. What checks this

| Rule | What catches a breach |
|---|---|
| INV-1 | `tests/unit/BundleLightProbesTest.cpp` |
| INV-2, INV-3, INV-4 | `tests/unit/BakeLightModelTest.cpp` |
| INV-5 | `tests/unit/BakeLightModelTest.cpp` and `tests/unit/BakeLightProbesTest.cpp` |
| INV-6, INV-7, INV-8, INV-9, INV-12, INV-13, INV-14, INV-15, INV-16, INV-17 | `tests/unit/BakeLightProbesTest.cpp` |
| § 4.12's light against exact transport | **nothing** in CI — `UTA-0292`'s scratch path tracer, run by hand |
| INV-10 | `tests/unit/BakeLightProbesTest.cpp`; **Partial:** `tests/unit/BakeGoldenTest.cpp` grades only the probes its fixture places |
| INV-11 | `tests/unit/PathTraceTest.cpp` |
| INV-18 | `tests/unit/BakeLightProbesTest.cpp`, `tests/unit/BundleLightProbesTest.cpp` and `tests/device/RenderProbeTest.cpp`. Whether it lowers the error on real maps: **nothing** in CI — `ut-ref`, run by hand |
| INV-19 | `tests/unit/BakePoolGlowTest.cpp`. That a bake passes its pools on, and the constants' look on real maps: **nothing** in CI |
| § 4.3's model looking like UT99's | **nothing**; § 15 |
| § 4.9, and UTA-0014's copy of § 4.3 | **nothing** until the renderer draws; tracked by UTA-0014, whose test compares its lights with `ubake`'s |
| The bake's cost on real maps | **Partial:** `tests/real/RealLightProbesTest.cpp` prints it; no CI leg runs it |

## 11. Cross-doc impact

- `docs/specs/UTA-0008-bundle-container-and-origin.md`, in the same change as
  the code: § 4.2's minimum-size table gains `LightProbe`; § 4.3 and § 4.4
  gain version `8` and `LPRB`; § 4.10's API and order clause gain it; INV-4 is
  annotated with version `8`.
- `docs/specs/UTA-0011-map-baker.md` — § 4.5's steps gain § 4.8's step 11, and
  § 4.3's `BAKER_REVISION` moves to `6`. Recorded when built.
- `docs/specs/UTA-0109-map-geometry.md` — § 9's line on coordinates for baked
  light says none are needed, and points here.
- `docs/specs/UTA-0110-lights-and-placements.md` — § 9's line on turning light
  numbers into colour points at § 4.3 here as the model UTA-0014 draws with.
- `docs/specs/UTA-0121-bot-path-seeds.md` — § 4.4 names
  `src/uworld/CollisionQuery.h` as where `isEmpty` and `trace` now live.
  Recorded when built.
- `CHANGELOG.md` — an `### Added` entry, and a `### Changed` entry for format
  version `8`.
- **`UTA-0292`:** `docs/specs/UTA-0156-zone-ambient-light.md` § 4.4 and
  INV-6, the ambient term withdrawn; `src/urender/Sky.h`'s `skyViewOf` moves
  to `ubundle`; `CLAUDE.md`'s baker revision; the three device tests that
  mirror `AMBIENT_SCALE`; `CHANGELOG.md`.
- ROADMAP UTA-0014 — a note naming § 4.3 and § 4.9 as its contract, the test
  that holds its copy of § 4.3 to `ubake`'s, and ZoneInfo's ambient light as
  its own.

## 12. Cold-eyes loop log

Rows live in `../reviews/UTA-0112-baked-light-probes-loop-log.md`.

## 13. Resource cost

- No new target and no new dependency.
- A probe is 84 bytes in the file. The count grows with the area of the
  level's non-sky surfaces, and the real-asset case prints it for every stock
  map.
- The bake's time grows with the probes, times 162 rays, times one plus the
  lights reaching each hit. The real-asset case prints it.

## 14. Migration / compatibility

**No `.utab` exists that version `8` orphans**: `0.1.0` has not been cut. A
version-`7` file is refused and baked over (UTA-0011 § 4.7).

## 15. Open questions

- **Whether § 4.3 looks like UT99.** Partly settled. The colour and intensity
  are UT99's own `FGetHSV`, read from its binary (UTA-0165), and so is the
  falloff (UTA-0187). The two reshaping effects are SurrealEngine's (UTA-0156). The cone is still
  this spec's. A change re-bakes every map, which costs nothing before `0.1.0`.
- **Whether 128 units and 162 rays are enough.** Neither was measured. The real
  tier prints the cost; the quality waits for the renderer.
  **The size half is settled: the user reviewed it on 2026-09-12 and kept 128
  units.** The reasoning was that nothing can judge the quality until UTA-0014
  draws, that a re-bake costs nothing before `0.1.0`, and that CTF-Face's
  236,231 probes — about 20 MB, against DM-Turbine's 642 — is the most open map
  in the game rather than the normal case. The quality half stays open.
- **Light leaking through thin walls.** If UTA-0014's blending cannot stop it
  alone, a per-probe mask would change `LPRB`.
- **Lights a script switches get no bounce.** UTA-0110's `LITE` keeps enough to
  revisit this with per-light transfer (§ 8).
- **Every decision in § 3 was made without the user**, who asked for that while
  away. They are the first thing to review. **Reviewed so far: decision 9's
  spacing only, on 2026-09-12, and kept.** The other nine have not been put to
  them individually and are still open.
