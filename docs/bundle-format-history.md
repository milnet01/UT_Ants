# Bundle format history

Which change brought each bundle format version, moved out of
`FORMAT_VERSION`'s comment in `src/ubundle/Bundle.h` on 2026-12-07
(`UTA-0615`). That comment keeps the current rule. A change that bumps the
version adds a line here.

| Version | Change |
|---|---|
| 2 | UTA-0052 § 4.7 added TEXS. |
| 3 | UTA-0011 § 4.10 added MATS. |
| 4 | UTA-0109 § 4.2 added GEOM. |
| 5 | UTA-0110 § 4.4 added PLAC and LITE. |
| 6 | UTA-0119 § 4.2 added MOVR. |
| 7 | UTA-0111 § 4.2 added COLL. |
| 8 | UTA-0112 § 4.2 added LPRB. |
| 9 | UTA-0040 § 4.1 gave each MATS record a parallax depth byte. |
| 10 | UTA-0162 § 4.1 gave each LITE record its strip fields. |
| 11 | UTA-0156 § 4.1 added ZONE, and § 4.2 gave each vertex its zone. |
| 12 | UTA-0015 § 4.1 gave each ZONE entry its fog flag. |
| 13 | UTA-0156 § 4.5 gave each LITE record its level brightness. |
| 14 | UTA-0164 § 4.1 added AOCC. |
| 15 | UTA-0263 § 4.2 gave each MATS record its flame look, and § 4.3 added FLAM. |
| 16 | UTA-0105 § 4.2 gave each MATS record its liquid look. |
| 17 | UTA-0269 gave each GEOM batch its pan rate (UTA-0109 § 4.2). |
| 18 | UTA-0276 gave each ZONE entry its pan speeds (UTA-0156 § 4.1). |
| 19 | UTA-0215 gave each ZONE entry its water flag and view tint. |
| 20 | UTA-0270 gave each MATS liquid look its MoveIce byte. |
| 21 | UTA-0286 gave each MATS record its fire look. |
| 22 | UTA-0277 § 4.1 gave each MATS record its tile kind. |
| 23 | UTA-0326 § 4.2 added SMSK. |
| 24 | UTA-0256 § 4.2 added LAMP and LPRB's added-lamps cubes. |
| 25 | UTA-0338 § 4.2 added SUN and LPRB's sun visibility. |
| 26 | UTA-0256 § 4.7 (UTA-0308) gave each LAMP record its restores flag and LPRB its switched-off cubes. |
| 27 | UTA-0350 § 4.3 added PSKY. |
| 28 | UTA-0349 added BAKR. |
| 29 | UTA-0055 § 4.4 gave each GEOM vertex its sway kind, weight and cell. |
| 30 | UTA-0387 gave LPRB each probe's sky visibility. |
| 31 | UTA-0391 gave PSKY its haze start. |
| 32 | UTA-0397 gave LPRB each probe's reach. |
| 33 | UTA-0439 gave each MOVR shape its still byte. |
| 34 | UTA-0272 gave each MATS material its pane byte. |
| 35 | UTA-0293 added VEGE, the grass. |
| 36 | UTA-0341 added PROP, the props a map places as models. |
| 37 | UTA-0478 added SNDS and the Sounds kind. |
| 38 | UTA-0493 § 4.2 gave each ZONE entry its pain flag and damage. |
| 39 | UTA-0512 stored each TEXS level with its own codec and length. |
| 40 | UTA-0053 added GRAD, the map's colour grade. |
| 41 | UTA-0527 gave each PLAC class the functions it defines. |
| 42 | UTA-0684 gave each ZONE entry its gravity, velocity, frictions and top falling speed. |
| 43 | UTA-0313 added MIST, the mist at a map's open edge. |
| 44 | UTA-0688 gave COLL the solids a map's recipe builds. |
| 45 | UTA-0700 gave each PLAC actor its slot in the level's own list, and UTA-0686 each MATS record its acid byte. |
