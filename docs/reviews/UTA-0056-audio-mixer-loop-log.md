# UTA-0056 — loop log

## Cold-eyes loop log

| Loop | Date | Lanes | Q1 | Q2 | Q3 | Q4 | Outcome |
|------|------|-------|----|----|----|----|---------|
| amend-0480 | 2026-11-19 | none | - | - | - | - | Amendment, not a review: no reviewer dispatched. UTA-0480 adds looping voices: § 4.5 says a loop skips items 1 and 2; § 3 item 8 and § 9 point to UTA-0480 for positional sound. |
| amend-0635 | 2026-12-07 | none | - | - | - | - | Amendment, not a review: no reviewer dispatched. § 4.8 names every `Mixer` call but `settings()` as locked, not only `play`, `stopAll` and settings changes; `startLoop`, `setLoop`, `stop` and `stats` already went through `Audio::withMixer`. |
