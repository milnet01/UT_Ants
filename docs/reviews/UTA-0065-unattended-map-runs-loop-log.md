# UTA-0065 — loop log

## Cold-eyes loop log

| Loop | Date | Lanes | Q1 | Q2 | Q3 | Q4 | Outcome |
|------|------|-------|----|----|----|----|---------|
| 0 | 2026-12-01 | none | - | - | - | - | Not a review. No gate: rule 14's gate is cancelled here (`CLAUDE.md` § Contract reviews). No review run: every new surface but INV-2 has a unit test, so building it tests the contract more cheaply. |
| impl | 2026-12-01 | none | - | - | - | - | Building it amended § 1, § 4.2, § 4.5, § 4.6 and INV-4: `ut-ants` takes the install before the bundle; the viewer opens flying, so the driver sends `walk` before `starts`; it sends a line at a time and times out per line; a run whose script replied `error` and so exited `EXIT_FAILED` is `fail`, not `broken`; a spawned body falls onto the floor rather than starting on it. No reviewer dispatched: the gate is cancelled here. |
