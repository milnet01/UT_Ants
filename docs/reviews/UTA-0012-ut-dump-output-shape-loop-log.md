# UTA-0012 — ut-dump output shape — loop log

The review record for `docs/specs/UTA-0012-ut-dump-output-shape.md`, kept
outside the spec per `spec-format.md` § 6. `review-contract` writes one row
per loop as it closes. Rows are never back-filled and a landed row is never
edited.

## Cold-eyes loop log

| Loop | Date | Lanes | Q1 | Q2 | Q3 | Q4 | Outcome |
|------|------|-------|----|----|----|----|---------|
| amend-0481 | 2026-11-19 | none | - | - | - | - | Amendment, not a review: no reviewer dispatched. UTA-0481 adds `slot` to § 4.7a, § 4.7c and § 4.7e, and a § 4.10 consumer row. |
| amend-0497 | 2026-11-22 | none | - | - | - | - | Amendment, not a review: no reviewer dispatched. UTA-0497 adds `--zone-at` and `--zone-at-file` to § 4.1, `zoneAt` as § 4.7f, and a § 4.10 consumer row. |
| amend-0508 | 2026-11-24 | none | - | - | - | - | Amendment, not a review: no reviewer dispatched. UTA-0508 adds `--wiring-classes` to § 4.1; UTA-0509 adds a § 4.10 consumer row. |
| amend-0508b | 2026-11-24 | none | - | - | - | - | Amendment, not a review: no reviewer dispatched. UTA-0508: § 4.1's `--wiring-classes` keeps every actor whose chain is cut short. |
| amend-0523 | 2026-11-26 | none | - | - | - | - | Amendment, not a review: no reviewer dispatched. UTA-0523 adds `--node-polygons` to § 4.1 and `surfaces.nodePolygons` to § 4.5. |
| amend-0522 | 2026-11-27 | none | - | - | - | - | Amendment, not a review: no reviewer dispatched. UTA-0522 adds `--embedded` to § 4.1 and § 4.7g `embedded`. |
| amend-0610 | 2026-12-07 | none | - | - | - | - | Amendment, not a review: no reviewer dispatched. UTA-0610: § 4.1's synopsis brackets `--install` and `--system` as optional, as the code and its usage text (UTA-0621) do, and says giving neither ends in the missing-`Engine` warning. |
| amend-0669 | 2026-12-09 | none | - | - | - | - | Amendment, not a review: no reviewer dispatched. UTA-0669 adds `--lights` to § 4.1, § 4.7h `lights`, `lighting.levelBrightness`, `zone` on `nodeList` and `embedded` rows, and a § 4.10 consumer row. |
| amend-0671 | 2026-12-09 | none | - | - | - | - | Amendment, not a review: no reviewer dispatched. UTA-0671 adds `ceilingGap`, `edgeFloorGaps`, `wallDistance`, `rotation` and `classChain` to § 4.7g, and a § 4.10 consumer row. |
| amend-0670 | 2026-12-09 | none | - | - | - | - | Amendment, not a review: no reviewer dispatched. UTA-0670 adds `--light-at-file` to § 4.1, § 4.7i `lightAt`, and a § 4.10 consumer row. |
| amend-0678 | 2026-12-10 | none | - | - | - | - | Amendment, not a review: no reviewer dispatched. UTA-0678 adds `bCollideActors` to § 4.7e's `blockers`, and a § 4.10 consumer row. |
| amend-0677 | 2026-12-10 | none | - | - | - | - | Amendment, not a review: no reviewer dispatched. UTA-0677 adds `waterZone` and `floorHit` to § 4.7g, and a § 4.10 consumer row. |
| amend-0677b | 2026-12-10 | none | - | - | - | - | Amendment, not a review: no reviewer dispatched. § 4.7g's `floorHit` skips a downward face unless it is two-sided (UT_MonsterHunt). |
| amend-0681 | 2026-12-17 | none | - | - | - | - | Amendment, not a review: no reviewer dispatched. UTA-0681 adds `meshRadius` to § 4.7g, and a § 4.10 consumer row. |
| amend-0689 | 2026-12-23 | none | - | - | - | - | Amendment, not a review: no reviewer dispatched. UTA-0689 adds `meshTop` to § 4.7g, and a § 4.10 consumer row. |
| impl | 2026-12-24 | none | – | – | – | – | UTA-0710 amended § 4.7e: a brush past `BRUSH_CORNER_LIMIT` prints no polygons and says why. No reviewer dispatched: the gate is cancelled here. |
| impl | 2026-12-24 | none | – | – | – | – | UTA-0717, corrected to the code: § 4.7d's key list gains `levelBrightness`. No reviewer dispatched: the gate is cancelled here. |
