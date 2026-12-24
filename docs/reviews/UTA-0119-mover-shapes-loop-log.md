# UTA-0119 — `ubake`: bake each mover's own shape — loop log

The review record for `docs/specs/UTA-0119-mover-shapes.md`, kept outside the
spec per `~/.claude/standards/spec-format.md` § 6. `review-contract` writes one
row per loop as it closes. Rows are never back-filled and a landed row is never
edited.

## Cold-eyes loop log

| Loop | Date | Lanes | Q1 | Q2 | Q3 | Q4 | Outcome |
|------|------|-------|----|----|----|----|---------|
| 1 | 2026-09-11 | 3 | 1 | 0 | 0 | 2 | 3 verified, 0 dismissed, all fixed. The placement formula's exact sine and cosine are stated as a departure from the engine's table, and INV-7's port and tolerance pinned; INV-1 is graded against bytes authored from § 4.2; INV-3's fixture gives every excluded actor a `Brush`, so each is excluded by the rule it isolates. One finding filed by one lane as Q4 is counted as Q1, as the other two filed it. |
| 2 | 2026-09-11 | 3 | 0 | 1 | 2 | 3 | 6 verified, 0 dismissed, all fixed; the cap, so the spec is accepted. INV-7 is a check on the document, exempt from being seen failing, and its port is one file in `tests/support/` that the real-asset case and UTA-0014 share; INV-6 names a shear that moves its square; INV-3 gains a mover that is not `Engine.Mover`; a `Model` that does not read keeps its refusal's code; § 7 prints the movers whose `Model` has no BSP. Two of the six came from open questions, one of them lane 2's, one lane 1's. |
| impl | 2026-12-03 | none | – | – | – | – | UTA-0542 amended § 4.5 step 1: a mover's surfaces wear their materials with the cloth and water marks cleared, so nothing on a mover sways (UTA-0055 § 4.1). No reviewer dispatched: the gate is cancelled here. |
| impl | 2026-12-24 | none | – | – | – | – | UTA-0697 amended INV-9 and § 6: a mover placed past the coordinate bound refuses the bake. No reviewer dispatched: the gate is cancelled here. |
| impl | 2026-12-24 | none | – | – | – | – | UTA-0708 amended § 4.2: location and postScale are bounded on read and write. No reviewer dispatched: the gate is cancelled here. |
