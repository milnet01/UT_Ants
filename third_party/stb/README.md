# stb — vendored

`stb_image_write.h`, the PNG encoder `apps/ut-ants/Png.h` wraps.
`UTA-0191` needs the viewer's capture folder to hold a picture the user can
open, and nothing in this tree wrote PNG before it.

`stb_image.h`, the PNG decoder `src/umat/Png.h` wraps, for the player's
replacement pictures (`UTA-0181`, `UTA-0106`). Same commit as the encoder.
`docs/standards/dependency-acquisition.md` § 2 question 4 is why it is
vendored rather than fetched — stb ships no build system at all, so there is
nothing whose build could produce a library to link. That is the same branch
`third_party/bc7enc/` and Dear ImGui take.

`stb_truetype.h`, the font reader and rasteriser `apps/ut-ants/Font.h` wraps,
for the map launcher's text (`UTA-0184`). Same commit as the encoder.

Only those three are vendored.

## Upstream

- **Repository:** <https://github.com/nothings/stb>
- **Commit:** `6b5799bae8a1fe3792691ef4b72ae26434c3e799` (2026-11-19)
- **Header versions:** `stb_image_write - v1.19`, `stb_image - v2.34`,
  `stb_truetype - v1.28`
- **Retrieved:** 2026-12-03; `stb_truetype.h` 2026-12-23

A vendored copy *is* its own pin, so there is no version to bump; this file
is what says which copy it is. Nothing in the build reads it — neither
`scripts/ci.sh` nor `.githooks/pre-push` mentions `third_party` — so whether
this copy has gone stale is a question somebody asks by hand.
`docs/standards/dependency-acquisition.md` § 4 admits that in as many words.

### What landed, and its checksum

    5d89edc8bffd848f3e138b2a1dbec67aadbed591894bde16ade7c83dc233af9b  stb_image_write.h
    dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020  stb_image.h
    428cfe93520f2aed5e413a220b0db5bba5b17e2ebe5a64e4a8efa9eeeb67ec5f  stb_truetype.h
    eb36e45c704dd0b59730115523e089b051852625b4db0a6fe76c991900af20e7  LICENSE

## Licence

MIT **or** the Unlicense, at our choice — either of which this project's
GPL-3.0 `LICENSE` absorbs. The upstream text is in `LICENSE` beside this
file, and the header repeats the same dual grant at its own end.

## How it is compiled, and what is switched off

`apps/ut-ants/Png.cpp` is the one translation unit in each binary that defines
`STB_IMAGE_WRITE_IMPLEMENTATION`. It also defines:

- `STBI_WRITE_NO_STDIO`, so the copy declares no `FILE`-taking entry point.
  Every write in this project goes through `core/FileSystem.h`, which reports
  an `Error` rather than setting `errno`, and a second file-writing path
  would report failures a different way.
- `STBIW_ASSERT(x) ((void)0)`, so a malformed call cannot `abort()` the
  client. `encodePng` validates its own arguments and returns an `Error`
  instead.

`src/umat/Png.cpp` is the one translation unit that defines
`STB_IMAGE_IMPLEMENTATION`. It also defines `STBI_ONLY_PNG`, so no other
decoder is compiled; `STBI_NO_STDIO`, for the encoder's reason;
`STBI_NO_HDR` and `STBI_NO_LINEAR`, which remove the only code calling the
maths library; and `STBI_ASSERT(x) ((void)0)`, so a malformed file cannot
`abort()` a bake. `decodePng` checks the header's size itself before any
pixel is allocated, and its own `STBI_REALLOC` refuses a buffer grown past
what that size needs.

`apps/ut-ants/Font.cpp` is the one translation unit that defines
`STB_TRUETYPE_IMPLEMENTATION`. stb_truetype does not guard against a hostile
font file, so only the font built into the program may reach it. It is in the
client alone, so its use of the maths library touches no bake.

## The maths, and why it does not reach `ADR-0002`

`docs/design.md`'s Determinism bullet rules out *"no platform maths library
in the simulation or the baker"*. This copy is in neither: it is called by
the viewer's capture path and by `map-pic` (`UTA-0316`), which write a debug
folder and a map's own picture, and contribute nothing to a bundle. So
`ADR-0002`'s ground — one map, recipe and baker version hashing to one bundle on any machine — is not in question here.

**It is worth stating anyway.** Measured 2026-12-03 with `nm -u` on the
compiled `apps/ut-ants/Png.cpp.o` (GCC 14, Release), the encoder calls one
maths library function, `frexpf`, from the Radiance HDR writer, which v1.19
no longer leaves out under `STBI_WRITE_NO_STDIO`. Nothing here writes HDR,
and `frexp` is exact on every platform. The only other libm names in the
file, `ceilf` and `floorf`, sit in a commented-out line of the JPEG path.
The PNG path — the only path this project uses — is integer throughout.

**The decoder is in the baker**, so for it the rule binds. Measured
2026-12-03 with `nm -u` on the compiled `Png.cpp.o` (GCC 14, Release): it
calls `malloc`, `realloc`, `free`, `memcpy`, `memmove`, `memset` and
`strlen`, and no maths library function.
