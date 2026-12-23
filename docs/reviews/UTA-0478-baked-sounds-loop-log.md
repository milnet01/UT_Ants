# UTA-0478 — loop log

## Cold-eyes loop log

| Loop | Date | Lanes | Q1 | Q2 | Q3 | Q4 | Outcome |
|------|------|-------|----|----|----|----|---------|
| impl | 2026-11-19 | none | – | – | – | – | Building it amended § 4.3, § 4.4, § 4.6, § 10, § 13 and INV-2's clause: the report's `sounds` member is shaped as `props` is, with `why`; a sound past `SOUND_LIMIT` is skipped and reported; the client makes no `--baker-version` check on the sound bundle, which records nothing to check it against; the launcher bakes the sound set once as it starts; INV-2's limit breach is the check dropped, since the check already runs after the vector is built; § 13 carries the measured sizes. No reviewer dispatched: the gate is cancelled here. |
| impl | 2026-12-06 | none | – | – | – | – | UTA-0590 amended § 4.6 item 4: the launcher's sound-set bake runs on a worker thread while the list draws, and a map's bake waits for it, so one `ut-bake` runs at a time. No reviewer dispatched: the gate is cancelled here. |
| impl | 2026-12-23 | none | – | – | – | – | UTA-0693 amended § 4.3: a sound past SOUND_BYTES_LIMIT bytes in total is skipped and reported. No reviewer dispatched: the gate is cancelled here. |
