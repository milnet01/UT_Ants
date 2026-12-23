<!-- ants-spec-format: 1 -->
# UTA-0273 — see-through water: refraction, depth tint and the shore fade

**Status:** accepted (2026-11-04), unreviewed. Contract reviews are cancelled
for this project (`CLAUDE.md` § Contract reviews); no review runs unless the
user asks.
**Kind:** feature.
**Source:** ROADMAP UTA-0273 (user-request-2026-10-02, split from UTA-0089).
**Builds on:** UTA-0089 (`docs/specs/UTA-0089-water-reflections.md`): its
water normal, its reflection and its tier switch.

**Layman:** looking into water shows what is under it, bent by the ripples;
deeper water looks darker; and the water's own picture fades out at the
shore, so the edge of a pool is soft rather than a hard line.

## 1. Goal

A Wet or Wave liquid drawn translucent shows what lies behind it, bent by
its ripple, darkened by how much water the light crosses, and with its own
picture faded where the water is shallow. At the tiers that do not draw it,
water draws exactly as UTA-0089 left it.

## 2. Problem

The translucent pass blends `ONE, ONE_MINUS_SRC_COLOR`
(`Pipelines.cpp`, the `blended` attachment state): a translucent surface adds
its colour and dims what is behind by it. That blend can only lighten or
dim the background uniformly. It cannot move it (refraction), cannot darken
it by an amount the surface does not itself add (depth tint), and the
surface cannot know how far behind it the background is: the depth image
has `VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT` alone
(`Renderer::Impl::createTargets`), so no shader reads it.

## 3. Scope decisions (agreed with the user)

1. **Water first, the cheap part already shipped** (user, 2026-10-02):
   UTA-0089 drew reflections, Fresnel and less tiling; this item is the
   costlier part, "measured".
2. **Its own tier row and a frame measurement** (the roadmap item, 2026-10-02).
3. **Ultra only, at first** (this spec's call, 2026-11-04). The target is
   60 fps on High with headroom (`CLAUDE.md` § Standing facts), and six maps
   still miss it (UTA-0352). A feature that costs on every frame with water
   in view goes where it costs that target nothing. Lowering it to High is a
   later decision, on § 13's measurement.

## 4. Design

### 4.1 Which surfaces refract

A batch refracts when the tier draws `Feature::WaterRefraction` and its
material is a liquid UTA-0089 reflects (`waterReflects`: Wet or Wave) and
its polyFlags are Translucent and not Modulated. Ice, opaque liquids,
modulated sheets and every other translucent batch keep the existing blend.

### 4.2 The pass order and the copy

The translucent pass splits in two:

1. every translucent batch that does not refract, as today;
2. then, only if a refracting batch is on the frame, the part of `hdr`'s
   drawn region it can read is copied into a new image, `sceneCopy`, of the
   same format and size; and the refracting batches draw.

So water refracts everything drawn before it, other translucent sheets
included. A translucent sheet in front of the water is in the copy too, and
reappears through the water slightly bent: an accepted approximation (§ 6).
No frame without a refracting batch on it pays for the copy.

UTA-0448: the part copied is each refracting batch's box as drawn, grown
by the furthest its ripple can bend what is behind: a tilt of at most 2, the difference of two unit vectors, at the box's
nearest view depth. A box reaching the near plane takes the whole region.
So the water reads only pixels copied this frame, and draws as a whole copy
would (INV-6). The bend's two constants live in `shaders/refraction_bend.h`,
which `water.glsl` and `urender/Refraction.h` both read.

### 4.3 Reading depth

The depth image gains `VK_IMAGE_USAGE_SAMPLED_BIT`. For the refracting
draws it is in `VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL`, attached for the
depth test and bound for sampling at once, which Vulkan allows because
nothing writes it. `sceneCopy` and the depth image are bound to the scene
shader as two sampled images. The texture array stays the last binding of
its set, since its count is variable.

### 4.4 The refracting blend

A fourth `Blending`, `Refract`: blending off, depth tested, not written.
The shader computes what the old blend did, and more:

```
thickness  = linear(depth at the pixel) - linear(the water's own depth)
offset     = the ripple's tilt (UTA-0089's water normal), in screen pixels,
             scaled by REFRACTION_PIXELS and divided by the water's distance
behind     = sceneCopy at the pixel + offset, or at the pixel itself where
             the offset sample's depth is nearer than the water
tint       = exp(-thickness * ABSORPTION)        per channel, red the most
fade       = smoothstep(0, SHORE_UNITS, thickness)
picture    = the liquid's picture (UTA-0105), times fade
colour     = picture + behind * tint * (1 - picture)
colour    += reflection * share                   UTA-0089's, unchanged
```

At `thickness` 0 with no offset, `tint` is 1 and `fade` is 0: the water
draws as the background alone, which is the soft shore. Where `fade` is 1,
`ABSORPTION` 0 and the offset 0, `colour` is the old blend's result,
`picture + background * (1 - picture)`.

`REFRACTION_PIXELS`, `ABSORPTION` and `SHORE_UNITS` are first values, set by
eye on § 13's maps and recorded there with how they were chosen. They are not
fitted to the original game, which draws none of this.

**As built, 2026-11-04** (`water.glsl`'s `seeThrough`):

- `picture` is the whole colour the old blend added, its reflection
  included, so the fade softens the reflection at the shore too. The
  formula's last line is folded into the one before it.
- `behind` is read unfiltered, at the very pixel whose depth was tested. A
  filtered read blended in that pixel's neighbours, and next to a nearer
  surface one of them was that surface: INV-5 failed on it.
- `REFRACTION_PIXELS` is pixels of a 1080-line view, for water 256 units
  from the eye, per unit of tilt.
- A sky window (`PF_FakeBackdrop`) never refracts: it draws the sky, not
  what is behind it.
- Acid takes `ACID_ABSORPTION` in `ABSORPTION`'s place, which keeps green
  and loses the rest within a pool's depth (UTA-0280). Acid is a Wet liquid
  over a zone that hurts, whose picture's mean is green (`liquidBody`). At
  every tier its picture is that mean, thinned, so what is under it shows.
- Water to swim in does the same with its own mean, on level faces only, and
  its ripple is calmed (UTA-0279). `safeWaters` (`LiquidPlaces.h`) says which
  liquids it is; one whose mean is red, green or brown keeps its picture.

### 4.5 Tiers

`Feature::WaterRefraction` is drawn from `Tier::Ultra` (`Tiers.h`). Below
it, no batch refracts, nothing is copied and the depth image is never
sampled.

## 5. Invariants

- **INV-1** — Below Ultra, water does not show its depth. A Wet square over
  a lit floor draws the same pixel at its centre whether the floor lies 16
  or 256 units below it, at High.
  *Test:* `tests/device/RenderRefractionTest.cpp`, "UTA-0273 INV-1".
  *Breaks when:* the refracting path or the copy runs below Ultra.
- **INV-2** — Deeper water is darker, red first. The same square at Ultra:
  the centre over the 256-unit floor is darker than over the 16-unit floor
  in every channel, and darker by more in red than in blue.
  *Test:* `tests/device/RenderRefractionTest.cpp`, "UTA-0273 INV-2".
  *Breaks when:* `thickness` is not read from the depth image, or `tint`
  is grey.
- **INV-3** — The shore is soft. Where the floor meets the water's plane,
  the pixel just inside the water's edge differs from the floor seen without
  any water by at most 4 levels a channel, at Ultra.
  *Test:* `tests/device/RenderRefractionTest.cpp`, "UTA-0273 INV-3".
  *Breaks when:* the picture is not faded by `thickness`.
- **INV-4** — A ripple bends what is behind. Over a checker floor, at Ultra,
  a Wave liquid with amplitude 128 changes more pixels against amplitude 0
  than the same pair does at High. *Amended 2026-11-04:* said 40, whose
  tilt bends the floor too little to count.
  *Test:* `tests/device/RenderRefractionTest.cpp`, "UTA-0273 INV-4".
  *Breaks when:* `behind` is read without the offset.
- **INV-5** — Nothing in front of the water shows through it. A red pillar
  standing in front of the pool, and nearer than it, never colours a water
  pixel beside its edge, at Ultra.
  *Test:* `tests/device/RenderRefractionTest.cpp`, "UTA-0273 INV-5".
  *Breaks when:* the offset sample is taken without the depth check.
- **INV-6** — Water reads only what this frame copied. A small, strongly
  rippling Wave, drawn after a Wave filling the view, draws the same pixels
  whether the frame before showed a red floor or a blue one, at Ultra.
  *Test:* `tests/device/RenderRefractionTest.cpp`, "UTA-0273 INV-6"; the
  reach itself, `tests/unit/RefractionReachTest.cpp`.
  *Breaks when:* the part copied is not grown by the bend.

## 6. Failure modes

- **A translucent sheet in front of the water** is in the copy and is drawn
  over by the water, so it shows bent through the water rather than crisp
  over it. Accepted: drawing it after the water would put sheets behind the
  water over it instead, which is worse.
- **The offset reaches past the drawn region** under dynamic resolution or a
  render scale: the sample is clamped to the region, so it repeats the edge.
- **Seen from below**, `thickness` is the distance to whatever is behind the
  surface above, and the same formula applies. Not tuned.
- **Two refracting surfaces overlap**: the second reads a copy without the
  first. Accepted, as both are water.

## 7. Tests

INV-1 to INV-6 are device tests, run on Mesa's CPU driver and the GPU under
the validation layer and sync validation, as every device test is. The
existing UTA-0089 and UTA-0105 device tests run at Medium and Low and must
pass unchanged.

## 8. Alternatives considered (and rejected)

- **Keep the existing blend and draw only the tint and the shore fade.** The
  blend cannot darken the background by more than the water adds, so the
  tint would be a wash of colour, not depth. Rejected.
- **A copy every frame.** It costs every frame, water or not. Rejected for
  the copy only when a refracting batch is drawn.
- **Screen-space refraction from the previous frame's image.** No copy, but
  it shows last frame's picture and its history breaks on a cut. Rejected.

## 9. Out of scope

- Refraction for glass (UTA-0272's panes): a later item if wanted.
- Caustics changes: UTA-0215 owns them.
- Lowering the tier to High: § 3 item 3.

## 10. What checks this

| Claim | Check |
|---|---|
| INV-1 to INV-6 | the device tests in § 7; INV-6's reach also its unit test |
| No copy without a refracting batch | **Partial:** § 13's measurement; no test counts copies |
| UTA-0089's look unchanged below Ultra | its own device tests, at Medium and Low |

## 11. Cross-doc impact

- `docs/specs/UTA-0089-water-reflections.md` § 9 names this item; no
  clause there changes.
- `CLAUDE.md` names no tier contents; nothing to change there.

## 12. Cold-eyes loop log

`docs/reviews/UTA-0273-see-through-water-loop-log.md`. No review runs: the
gate is cancelled for this project.

## 13. Resource cost

To be measured when built: `ut-bench frame` at Ultra, 3840x2160, on maps
with water in view (DM-ArcaneTemple's pool, AS-OceanFloor), the refraction
on against off in one job, the copy's time named apart. Recorded here with
the date.

**Measured 2026-11-04**, RX 6600, `ut-bench frame --size 3840x2160
--render-scale 1`, both maps freshly baked (baker 74). Off is `--tier high`, the
nearest tier without it; its scene pipelines also march fewer parallax steps. The figure is
the translucent step's median GPU time over every still frame, two runs
each:

| Map, views | Off | Copy only | On |
|---|---|---|---|
| DM-ArcaneTemple, three over the central pool | 4.00 to 4.08 ms | 5.25 ms | 5.33 to 5.46 ms |
| AS-OceanFloor, two over its pond | 1.40 to 1.50 ms | 1.98 ms | 2.15 to 2.18 ms |

"Copy only" is a throwaway build in which the copy runs and the water draws
with the old blend. So the copy is most of the cost, 0.6 to 1.2 ms, and the
refracting shading 0.1 to 0.2 ms. Why the same-size copy costs twice as much
on one map is not known. `UTA-0448` takes it up.

**The first values**, chosen 2026-11-04 by eye on DM-ArcaneTemple's pool,
Ultra against High from the same cameras: `REFRACTION_PIXELS` 64, since 24
moved the floor two or three pixels; `ABSORPTION` red 0.0046, green 0.0018,
blue 0.0009 a unit, about half the red gone in 150 units; `SHORE_UNITS` 24.
The floor reads slightly greener through the water and the seam at the
wall is softer; the bend is hard to see in a still.

**Measured 2026-12-02** (`UTA-0448`), RX 6600, the same flags, maps
re-baked (baker 85), new cameras over the same water, the translucent
step's median over 120 still frames, three runs alternating with the
build before. Copying a quarter of the region cost a quarter as much, and
leaving `hdr` in place without a copy saved nothing, so the cost is the
pixels moved, not a layout change. The whole copy alone cost 0.41 to 0.56
ms on both maps, so the doubling on DM-ArcaneTemple measured 2026-11-04 did
not recur.

| Map, view | Whole copy | Part copied |
|---|---|---|
| AS-OceanFloor, its pond seen from below | 0.95 ms | 0.59 ms |
| AS-OceanFloor, a second view of the pond | 0.59 ms | 0.59 ms |
| DM-ArcaneTemple, its pool from the doorway | 1.16 ms | 1.16 ms |
| DM-ArcaneTemple, its pool from the bank | 1.48 ms | 1.46 ms |

Near water, the bend's bound covers the whole region, so those views
save nothing. A cap on the bend in `water.glsl` would shrink it, at the cost
of the look up close.

