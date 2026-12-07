# UTA-0015 — volumetric fog, light shafts and the flashlight — loop log

The review record for `docs/specs/UTA-0015-volumetric-fog.md`, kept outside
the spec per `~/.claude/standards/spec-format.md` § 6. `review-contract` writes
one row per loop as it closes. Rows are never back-filled and a landed row is
never edited.

## Cold-eyes loop log

| Loop | Date | Lanes | Q1 | Q2 | Q3 | Q4 | Outcome |
|------|------|-------|----|----|----|----|---------|
| amend-UTA-0262 | 2026-10-02 | none — no reviewer was dispatched; the gate is cancelled for this project | – | – | – | – | Amended by UTA-0262, not a review loop: the glow's colour is decoded from sRGB (§ 4.3, INV-11), and § 7 step 2 refits glow to `1e-3` and fog to `1.25e-2`, scored by depth band as well as by pixel. |
| impl | 2026-12-06 | none | – | – | – | – | UTA-0586 amended § 4.3 and § 4.4: stage 1 walks the slots `cluster.comp` marks as scattering, two words a cluster after the lists, and `FogConstants`' word at 76 is unused, the marks reading `frame.flashlight`. No reviewer dispatched: the gate is cancelled here. |
| impl | 2026-12-07 | none | – | – | – | – | UTA-0601: § 4.3 excepts a `PF_Modulated` surface from fogging, as `scene.frag` has drawn it since UTA-0271. No reviewer dispatched: the gate is cancelled here. |
