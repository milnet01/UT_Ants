# UTA-0341 — mesh decorations — loop log

The review record for `docs/specs/UTA-0341-mesh-decorations.md`, kept outside the spec
per `~/.claude/standards/spec-format.md` § 6. `review-contract` writes one row
per loop as it closes. Rows are never back-filled and a landed row is never
edited.

## Cold-eyes loop log

| Loop | Date | Lanes | Q1 | Q2 | Q3 | Q4 | Outcome |
|------|------|-------|----|----|----|----|---------|
| impl | 2026-11-05 | none: no reviewer dispatched (gate cancelled for this project) | — | — | — | — | Built on branch uta-0341-props. Found in building: a mesh and a class can share a name (SS 4.1 item 4); prop skins at the surface upscale put MH-Vale_Evelyn over the texture budget, so PROP_UPSCALE 2 and INV-13 (SS 4.4). SS 13 measured. |
| amend | 2026-11-05 | none: no reviewer dispatched (gate cancelled for this project) | — | — | — | — | Origin UTA-0450: the older Mesh class read from Tris (SS 4.2, SS 9), INV-14 added; layout measured on 751 Mesh exports. Baker revision 78. |
| amend | 2026-12-03 | none: no reviewer dispatched (gate cancelled for this project) | — | — | — | — | Origin UTA-0531: § 4.1 item 4 also needs the mesh to hold a frame; a mesh with FrameVerts and no AnimFrames is skipped and named, where it crashed the bake. |
| amend | 2026-12-07 | none: no reviewer dispatched (gate cancelled for this project) | — | — | — | — | Origin UTA-0611: § 4.2 names the reader's refusal of an export with no serialised data. |
| amend | 2026-12-10 | none: no reviewer dispatched (gate cancelled for this project) | — | — | — | — | Origin UTA-0667: SS 4.2 item 6 is eight values, RemapAnchors and an int32, measured on 6,069 LodMesh exports. Baker revision 93. |
| impl | 2026-12-23 | none | — | — | — | — | UTA-0693 amended § 4.1: the lookup passes over any export that is not a mesh, props share one read of a mesh, and a prop past PropLimits is skipped. No reviewer dispatched: the gate is cancelled here. |
| impl | 2026-12-24 | none | — | — | — | — | UTA-0697 amended § 4.1: a prop placed past the coordinate bound is skipped. No reviewer dispatched: the gate is cancelled here. |
