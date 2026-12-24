# UTA-0113 — the recipe format — loop log

The review record for `docs/specs/UTA-0113-recipe-format.md`, kept outside the
spec per `~/.claude/standards/spec-format.md` § 6. `review-contract` writes
one row per loop as it closes. Rows are never back-filled and a landed row
is never edited.

## Cold-eyes loop log

| Loop | Date | Lanes | Q1 | Q2 | Q3 | Q4 | Outcome |
|------|------|-------|----|----|----|----|---------|
| impl | 2026-11-11 | none | – | – | – | – | UTA-0019 moved the line reader to `core::IniText`; § 4.2 says so. No reviewer dispatched: the gate is cancelled here. |
| impl | 2026-11-28 | none | – | – | – | – | UTA-0053 added version 9's `[grade]`; § 9 names it. No reviewer dispatched: the gate is cancelled here. |
| impl | 2026-12-07 | none | – | – | – | – | UTA-0609 sweep: § 4.4 points to `bakeDigest`'s comment in `src/urecipe/Recipe.h` for the digest bytes; § 4.2's example names textures DM-Deck16][ uses and comments out the elided `sha256` (baked clean at version 1). No reviewer dispatched: the gate is cancelled here. |
| impl | 2026-12-23 | none | – | – | – | – | UTA-0454 amended § 4.3: the shipped recipes are looked for beside the program first, as a release archive holds them. No reviewer dispatched: the gate is cancelled here. |
| impl | 2026-12-24 | none | – | – | – | – | UTA-0699 amended § 4.2: a heading ends at the last `]` before any `#`. No reviewer dispatched: the gate is cancelled here. |
