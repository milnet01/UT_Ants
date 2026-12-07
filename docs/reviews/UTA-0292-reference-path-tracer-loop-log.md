# UTA-0292 — reference path tracer — loop log

The review record for `docs/specs/UTA-0292-reference-path-tracer.md`, kept
outside the spec per `~/.claude/standards/spec-format.md` § 6. `review-contract`
writes one row per loop as it closes. Rows are never back-filled and a landed
row is never edited.

## Cold-eyes loop log

| Loop | Date | Lanes | Q1 | Q2 | Q3 | Q4 | Outcome |
|---|---|---|---|---|---|---|---|
| impl | 2026-12-03 | none | – | – | – | – | UTA-0560 amended § 4.2: a light file that cannot be written puts an `error` member in the `written` report, which exits 1. No reviewer dispatched: the gate is cancelled here. |
| impl | 2026-12-07 | none | – | – | – | – | UTA-0611 amended § 4.3's quote to the code: the terms are `dot(directAsShown(direct), LUMA)` and `dot(indirectAsShown(indirect, open), LUMA)`, the same values as before. No reviewer dispatched: the gate is cancelled here. |
