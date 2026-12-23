# UTA-0326 — baked shadow mask — loop log

The review record for `docs/specs/UTA-0326-baked-shadow-mask.md`, kept
outside the spec per `~/.claude/standards/spec-format.md` § 6. `review-contract`
writes one row per loop as it closes. Rows are never back-filled and a landed
row is never edited.

## Cold-eyes loop log

| Loop | Date | Lanes | Q1 | Q2 | Q3 | Q4 | Outcome |
|------|------|-------|----|----|----|----|---------|
| impl | 2026-10-07 | none — implementation, no reviewer dispatched | - | - | - | - | Building SS 4.3 found no decoder for the bundle's BC7 alpha; SS 4.3 now records the Cutouts argument bakeShadowMask takes |
| impl-2 | 2026-10-07 | none — implementation, no reviewer dispatched | - | - | - | - | SS 7 item 3's image comparison found DM-Crane's two-sided sky clouds dark under the mask; SS 4.3 now pairs a two-sided non-liquid chart's lights on both sides, baker revision 44 |
| amend-UTA-0322 | 2026-10-17 | none — no reviewer was dispatched; the gate is cancelled for this project | – | – | – | – | Amended by UTA-0322, not a review loop, recording what was built and measured: § 4.2's SHADOW_MASK_ATLAS_LIMIT is 8192, and § 13 its cost. |
| impl | 2026-12-03 | none | – | – | – | – | UTA-0562: `drawsDirectly` now calls `litDirectly`, as § 4.1 said it would, so a spot of cone 0 is drawn only for a fog volume; § 4.1's extra case names it. No reviewer dispatched: the gate is cancelled here. |
| impl | 2026-12-23 | none | – | – | – | – | UTA-0694 amended § 4.3: a chart too large for the atlas holds no texels while it is baked. No reviewer dispatched: the gate is cancelled here. |
