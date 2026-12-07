# Exposure: superseded fits

The fits `EXPOSURE` in `src/urender/Frame.cpp` no longer ships, moved out of
its comment on 2026-12-07 (`UTA-0595`). The constant keeps its current fit
and how to refit it. `docs/specs/UTA-0014-vulkan-draw-path.md` § 4.10 says
why the exposure is measured; the scores are here, in the order they were
fitted. `SS` means § of the item's spec.

SS 4.10: fixed, with no adaptation. Measured, not chosen: the exposure whose
displayed frames best match the original game's over DM-Deck16]['s
PlayerStart views, drawn from the same cameras. UTA-0156 fitted 2.41 and set
2.4; UTA-0162's strip lights moved the fit to 3.05, and 3.0 has the lower
block error of the two nearest. UTA-0156's cylinder fade moved it to 3.18,
and 3.2 has the lowest block error of 3.0, 3.1 and 3.2. The method and
scripts are on UTA-0156.
UTA-0165's FGetHSV brightness lifts every light, so it was refitted over
DM-Deck16][, AS-Frigate and DM-Fetid at once, fog zeroed and with
AMBIENT_SCALE fitted alongside: pooled block RMS 42.2 at ambient 1.5 and
exposure 2.20, per map 45.8, 40.3 and 40.5, where the linear model at 3.2
had scored 46.2, 40.3 and 42.8.
UTA-0165 then found every light scaled by LevelInfo.Brightness (UTA-0156
SS 4.5) and UTA-0166 gave every light a shadow; refitted with AMBIENT_SCALE
on baker revision 17, fog zeroed, the joint exposure is 5.53 at ambient 0.5,
pooled block RMS 36.6, per map 37.5, 34.3 and 40.8. Each map's own best
exposure is 5.26, 5.68 and 5.76, where before it they were 4.22, 3.24 and
8.10 (ut-ants-uta0156/sweepamb17b.sh).
UTA-0168 let light through PF_NotSolid, which AS-Frigate's lanterns had
blocked; refitted on baker revision 18 the same way. By ambient: 0.25
exposure 5.85, RMS 36.1; 0.5 exposure 5.38, RMS 35.7, per map 37.3, 32.4 and
40.8; 1.0 exposure 4.49, RMS 36.6. At ambient 0.5 the maps' own best
exposures are 5.26, 5.38 and 5.80, AS-Frigate's falling from 5.76. Scored at
5.3, 5.4 and 5.5, only DM-Deck16][ moves, 37.3, 37.3 and 37.4; 5.4 is the
nearest tenth to the fit (ut-ants-uta0156/sweepamb18.sh).
UTA-0187 made light meet texture on display values, which changes what a
unit of light is worth; refitted jointly with DISPLAY_LIGHT_POWER 1.6 and
AMBIENT_SCALE 1 on baker revision 21, its joint k was 6.16
(ut-ants-uta0187/sweep187b.py, r21-c1.6-a1).
UTA-0192 then took the toe out of the tone map, which had been darkening
every dim surface, so less exposure reaches the same displayed brightness.
Refitted on the SAME renders -- the display transform is applied offline, so
no re-render was needed (ut-ants-uta0192/tonefit.py, decompose.py).
Two scorings, because the tone map is the thing that moved. Tone mapped per
BLOCK, as every fit before this one: 4.19, pooled block RMS 32.49. Tone
mapped per PIXEL and then blocked: 4.52, pooled 32.29, per map 28.8, 36.8
and 32.3. The pixel figure is the faithful one: the original's blocks are
means of display-space bytes, so applying a non-linear operator to a
40-pixel linear mean is the wrong order. The block figure is kept because
light.glsl's numbers are in that space.
Those are at AMBIENT_SCALE 1. Removing the toe also moves THAT constant's
optimum to 0.75 (light.glsl carries the re-score), and the exposure is the
joint k of the pair actually shipped: pooled 32.01 per pixel at A 0.75,
against 32.29 at A 1 and 33.27 at A 1.3, per map 28.7, 36.4 and 31.9
(ut-ants-uta0192/crosscheck2.py).
