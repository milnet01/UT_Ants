<!-- ants-spec-format: 1 -->
# UTA-0181 — use replacement pictures from a local folder

**Status:** shipped (2026-12-01).
**Kind:** feature.
**Source:** ROADMAP UTA-0181 (user-request-2026-09-17), with UTA-0106
(user-request-2026-09-10).
**Pairs with:** UTA-0106, the PNG decoding this spec's bake uses. It has no
spec of its own: its contract is § 4.3 here.

**Layman:** A player drops a PNG named after a texture into a folder on their
own machine, and every map using that texture shows the new picture once it
is baked again.

## 1. Goal

A PNG in `<data directory>/replacements/<package>/` stands in for the texture
it is named after, in every map whose bake reaches that package. The bake's
name covers the PNG's bytes, so changing, adding or removing one re-bakes the
maps it can reach and no others. A map's recipe can turn one replacement off.

## 2. Problem

1. **A texture can only be the install's own.** `ubake::makeVariant` builds
   each material from `upkg::readTexture`, through `umat::resolve`, and
   nothing else reaches `umat::generate`, although `generate` was specified
   to take a replacement (UTA-0009 § 3 decision 4). The user asked for every
   option against the tiled look, downloaded textures included
   (UTA-0181, 2026-09-17).
2. **Nothing reads a PNG.** `third_party/stb/` holds only
   `stb_image_write.h`; its `README.md` says the loader was not copied
   because nothing read an image.
3. **A new bake input must reach the name.** `docs/design.md` § Content
   addressing: *"Every other bake input must be covered by one of the three,
   or the name is a lie."* `detail::bakeNameOf` hashes the baker version, the
   recipe, the map and its import closure, and nothing else.

## 3. Scope decisions (agreed with the user)

- **The folder works alone** (user, 2026-12-01). No recipe line is needed;
  the recipe may only turn a replacement off. This replaces the 2026-09-05/09
  wording *"referenced by the recipe"* (UTA-0009 § 3 decision 4, UTA-0113
  § 3), which this spec amends (§ 11).
- **PNG only** (user, 2026-09-10, UTA-0106).
- **The replacement is supplied locally and never committed** (user,
  2026-09-05 and 2026-09-09; ADR-0003). A bundle baked with one is the
  player's own, like every bundle.
- **UTA-0106 lands with this item as one feature** (user, 2026-10-03).

## 4. Design

### 4.1 The folder

```
<fs::dataDirectory()>/replacements/<package>/<path>.png
```

- `<package>` is a package name: the map's own folded stem for textures the
  map embeds, else the package holding the texture.
- `<path>` is the texture's groups, outermost first, then its name, joined
  by `.` — the `<path>` of `umat::materialId`. `GenFluid.Water.BlueWater`
  is `replacements/GenFluid/Water.BlueWater.png`.
- **For one map only** (UTA-0721): a file in the folder named for the map,
  itself named `<package>.<path>.png` in full, replaces that texture in that
  map alone, and wins over a file for every map.
  `replacements/mh-boat/motc.thunderbolt.paya.png` changes one map's sails.
- Both are matched **folded** (ASCII `A`–`Z` to `a`–`z`, as UTA-0011 § 4.4
  folds), and `.png` is matched case-insensitively. Anything else in the
  folder — other extensions, nested folders, files in `replacements/`
  itself — is ignored.
- A symbolic link is followed; what counts is a regular file at its end.

**The library looks nowhere by itself.** `BakeRequest` gains
`std::filesystem::path replacements`; empty, the default, uses none, as
`recipes` does. `ut-bake` passes `fs::dataDirectory() / "replacements"`,
`--replacements <dir>` names another, and `--no-replacements` passes empty.
The two together are refused, as is either in a form that bakes no map.
Tests and the real-asset tier pass a folder of their own or none, so a
developer's own pictures never reach a test.

### 4.2 The name

The folders that count are those whose folded name is the map's folded stem
or a closure entry's name (UTA-0011 § 4.4). Every `.png` in them enters the
name, whether or not the map draws that texture: the name exists before the
bake (`Name.h`'s header), and which textures a map draws is known only by
baking it. A replacement therefore re-bakes every map reaching its package,
including some that never draw it.

UTA-0011 § 4.4's byte string changes:

1. The text becomes `uta-bake-name-2`.
2. A new item follows item 3 (the recipe): the replacement count as four
   bytes, little-endian, then for each replacement in ascending bytewise order
   of its key, the key, `LF`, and either `0x01` and the 32-byte SHA-256 of the
   file's bytes, or `0x00` for a file that could not be read. The key is the
   folded package, `/`, and the folded file name without `.png`. Equal keys
   (§ 4.5) are ordered by digest, an unreadable file first.

`ubake::findReplacements` lists them (`src/ubake/Replacements.h`).
`NameInputs` gains `std::vector<Replacement> replacements`; `bakeName` gains
the folder as a parameter, empty meaning none, and hands the list it counted
to the bake, which uses no other.

### 4.3 Decoding (UTA-0106)

```cpp
namespace uta::umat {
/// An RGBA image from PNG bytes. MalformedData for bytes that are not a PNG or
/// do not decode; InvalidArgument for a header wider or taller than
/// ubundle::MAX_TEXTURE_EDGE, refused before any pixel is allocated.
[[nodiscard]] Result<Image> decodePng(std::span<const std::byte> bytes);
}
```

`stb_image.h` is vendored beside `stb_image_write.h`, at the same upstream
commit, under `docs/standards/dependency-acquisition.md` § 2 question 4,
which routes `stb_image_write.h`. It is compiled into `uta_umat` in one
translation unit with `STBI_ONLY_PNG` and `STBI_NO_STDIO`. Every PNG colour
type and bit depth decodes to 8-bit RGBA. The pixels are taken as sRGB, as
the original textures are; a `gAMA` or `iCCP` chunk is ignored. Data that
unpacks to more than about twice what the header's size needs is
`MalformedData`, and a block that cannot be had is `OutOfMemory` (UTA-0695).

### 4.4 Into the material

`makeVariant` uses the replacement in place of `umat::resolve`'s picture,
for both the opaque and the masked variant, unless the recipe's assignment
says `replacement = false`. Then:

1. **Alpha** follows UTA-0009's rule for a replacement: the masked variant
   keeps the PNG's alpha as given, the opaque variant sets it to 255, and no
   fill runs.
2. **Size.** Let `S` be the original texture's size after
   `umat::toPowerOfTwo`, and `R` the replacement's after the same. The
   material is stored at `S × f`, where `f` is the largest of 1, 2 and 4 that
   does not exceed the material's upscale cap (`makeVariant`'s `upscaleCap`)
   and for which `S × f` fits inside `R` in both axes; `f` is 1 when none
   does. `umat::upscaleFactor` then holds `f` inside UTA-0052's output edge,
   as it holds any upscale. `R` is resampled to `S × f` per axis: halved with a box filter where
   it is larger, stretched as `toPowerOfTwo` stretches where it is smaller,
   so a replacement with a different shape takes the original's.
3. **Recorded as an upscale.** The stored `sourceWidth` and `sourceHeight`
   are `S`, so `TEXS` reads the factor as `f`, inside `MAX_UPSCALE_FACTOR`.
   The renderer's detail repeats (`urender/Materials.cpp`, UTA-0275) divide
   the picture's source size by the grain's, so they stay the original's.
   The surface mapping already comes from the original (`makeVariant` keeps
   `uSize` and `vSize` from `base`).
4. **No requested upscale runs on a replacement.** It is used as supplied,
   resized only as item 2 says.

A replaced material bypasses the texture cache (UTA-0148): its key hashes the
picture given to `generate`, which would make the same key for a different
material. The cut-out shadows use (UTA-0326), the tile judgement (UTA-0277)
and the grass map (UTA-0293) still read the original picture; the mean
colour and the glow read the replacement.

### 4.5 What is refused, and how

A bad replacement never stops a bake. The texture keeps its original picture,
and `BakeResult` gains `std::vector<SkippedReplacement> skippedReplacements`
(file path and reason), which `ut-bake` reports as it reports
`skippedSounds`:

- `decodePng` refuses the bytes, or memory runs out while the picture is read
  and sized (UTA-0695);
- two files fold to one key, as `Wall.png` and `wall.png` can on Linux:
  neither is used, both are reported, both enter the name;
- the file cannot be read, when the name lists it or when the bake opens it.

### 4.6 The recipe key

`[material <package>.<path>]` gains `replacement = <bool>`, recipe version
10. `MaterialAssignment` gains `std::optional<bool> replacement`. `true` is
the default and changes nothing; `false` keeps the original picture. It
enters `bakeDigest` as the other optional fields do, and a recipe that does
not use it keeps its version and digest (UTA-0113 § 4.4).

## 5. Invariants

- **INV-1** — The name covers every PNG in a counted folder and nothing in
  any other. Changing one byte of a PNG in the map's own package folder, or in
  a closure package's, changes `bakeName`; adding a PNG in the folder of a
  package outside the closure does not; an empty folder and no folder give
  the same name.
  *Test:* `tests/unit/BakeTest.cpp`, "a replacement enters the bake name",
  and "replacements enter the byte string counted, after the recipe".
  *Breaks when:* the folders are not matched folded, or every folder is
  hashed, or the count is left out.

- **INV-2** — A replaced texture draws the PNG. Baking the fixture map with a
  solid red PNG for its texture makes that material's mean colour (the
  bake's `materialLight`, read from the picture the material is made from)
  red; with `replacement = false` it is the original's.
  *Test:* `tests/unit/BakeReplacementTest.cpp`, "a replacement draws its own
  picture".
  *Breaks when:* `makeVariant` reads the replacement but passes `resolve`'s
  picture on, or the recipe key is ignored.

- **INV-3** — A replaced material is stored at `S × f` with source size `S`,
  per § 4.4 item 2. For a 64×64 original and an upscale cap of 4: a 64×64 PNG
  gives 64×64, a 100×100 PNG 128×128, a 1024×512 PNG 256×256 and a 16×16 PNG
  64×64; with a cap of 2, the 1024×512 PNG gives 128×128. Each records
  source 64×64.
  *Test:* `tests/unit/BakeReplacementTest.cpp`, "a replacement is stored as an
  upscale of the original": these figures on `umat::replacementFactor`, and a
  bake of the fixture's 4×4 Floor with a 6×6 PNG stored at 8×8, source 4×4.
  *Breaks when:* the replacement's own size is recorded as the source, which
  makes `TEXS` read factor 1 and the detail grain repeat by the size ratio.

- **INV-4** — The masked variant keeps the PNG's alpha and the opaque one has
  alpha 255.
  *Test:* `tests/unit/BakeReplacementTest.cpp`, "a replacement keeps its own
  alpha".
  *Breaks when:* the fill runs on a replacement, or one variant's alpha rule
  is applied to both.

- **INV-5** — A PNG from the player's disk is untrusted input. A header wider
  or taller than `ubundle::MAX_TEXTURE_EDGE` is refused before any pixel is
  allocated; truncated or corrupt bytes are refused; neither crashes or stops
  the bake, and each appears in `skippedReplacements`.
  *Test:* `tests/unit/PngDecodeTest.cpp` (a 16384-wide header, a truncated
  file, random bytes) and `BakeReplacementTest.cpp`, "a bad replacement
  leaves the original".
  *Breaks when:* the size is checked after `stbi_load_from_memory`, or a
  decode error is returned from the bake.

- **INV-6** — Two files folding to one key are both reported and neither is
  used.
  *Test:* `tests/unit/BakeReplacementTest.cpp`, "two files for one texture
  use neither"; it creates both names, and skips with a stated reason on a
  file system that folds them into one.
  *Breaks when:* the first file listed wins, which depends on directory
  order.

- **INV-7** — The library reads no replacement folder it was not given. With
  `XDG_DATA_HOME` pointing at a folder holding a replacement for the fixture's
  texture, a bake with an empty `replacements` draws the original.
  *Test:* `tests/unit/BakeReplacementTest.cpp`, "the bake looks in no folder
  by itself".
  *Breaks when:* `bakeToDirectory` falls back to `fs::dataDirectory()`.

- **INV-8** — `replacement = false` round-trips through `write` and `parse` at
  recipe version 10, and a recipe without it is written at its old version
  with its old `bakeDigest`.
  *Test:* `tests/unit/RecipeFormatTest.cpp`, "the replacement key".
  *Breaks when:* `versionOf` raises every recipe to 10.

## 6. Failure modes

- **A replacement has a different shape** from the original: it is stretched
  to the original's shape, since the surface mapping is the original's.
  Nothing warns.
- **Several bakes decode 8192×8192 replacements at once**: 256 MiB each, as
  RGBA. § 13.
- **The folder is huge**: every PNG in a counted package's folder is read and
  hashed on every bake of a map reaching it. § 13.
- **A replacement changes between the name and the bake**: the name hashed
  the old bytes and the bake reads the new. The same holds for the
  install's packages; nothing guards it. The map is read once, for both.
- **Block compression damages a picture**: no per-picture way to store one
  uncompressed. § 9.
- **Two players' bakes of one map get different names** when one has
  replacements, so the name alone cannot tell a server they hold the same
  level (ADR-0002). A player's own recipe (UTA-0113 § 4.3) already does the
  same; the networking work (UTA-0026) compares what gameplay reads.

## 7. Tests

All `unit`, in `tests/unit/`, building fixture PNGs with the vendored
`stb_image_write.h`:

- `PngDecodeTest.cpp` — `decodePng`: colour types and bit depths to RGBA8,
  and INV-5's refusals.
- `BakeReplacementTest.cpp` — INV-2 to INV-7, on `BakeFixture`'s map.
- `BakeTest.cpp` — INV-1, beside the name's existing tests; its INV-4 vector
  is re-recorded for `uta-bake-name-2`.
- `RecipeFormatTest.cpp` — INV-8.
- `BakeGoldenTest.cpp` — re-recorded for the `BAKER_REVISION` bump.

Each new test is run against the code before its fix and seen to fail.

## 8. Alternatives considered (and rejected)

- **A recipe line per replacement.** The 2026-09 rule. Rejected by the user
  2026-12-01: a shared texture appears on many maps, and one file should
  cover them all.
- **Hash only the PNGs the map draws.** Exact, but which textures a map draws
  is known only by baking it, and the name must exist first.
- **Record the replacement's own size as the source.** Factor 1 always, and
  no upscale cap; rejected because the detail grain's repeat is computed from
  the source sizes (§ 4.4 item 3).
- **Refuse the bake on a bad PNG.** One broken file in a downloaded pack
  would stop every map reaching its package.
- **lodepng or libpng.** stb is already vendored, and its loader is the same
  route and the same pin.

## 9. Out of scope

- A per-picture option to store a replacement uncompressed — deferred; not
  yet queued.
- Making replacements: the optional enlarging tool — tracked by UTA-0107.
- Breaking the repeat of a tiled texture — tracked by UTA-0180.
- Replacing what is not drawn from a material's picture — a fire texture's
  replayed sparks, a liquid's own look — deferred; not yet queued. Their
  still picture is replaced like any other, as are a prop's skin and a sky's
  textures.

## 10. What checks this

| Rule | What catches a breach |
|------|----------------------|
| INV-1 | `tests/unit/BakeTest.cpp` |
| INV-2, INV-3, INV-4, INV-6, INV-7 | `tests/unit/BakeReplacementTest.cpp` |
| INV-5 | `tests/unit/PngDecodeTest.cpp`, `tests/unit/BakeReplacementTest.cpp` |
| INV-8 | `tests/unit/RecipeFormatTest.cpp` |
| The vendored loader matches its recorded checksum | **nothing** — `dependency-acquisition.md` § 4: nothing reads a vendored copy's record |
| Every PNG decoder bug | **Partial:** INV-5's three inputs; no fuzzing |

## 11. Cross-doc impact

- `docs/specs/UTA-0011-map-baker.md` § 4.4: the byte string's new item and
  tag, amended in place.
- `docs/specs/UTA-0113-recipe-format.md` § 3 and § 9, and
  `docs/specs/UTA-0009-material-from-texture.md` § 3 decision 4 and the
  out-of-scope line naming UTA-0106: point here.
- `docs/design.md` § Content addressing: replacements are a fourth covered
  input.
- `third_party/stb/README.md`: the loader, its checksum and why.
- `README.md`: where the folder is and how a file is named.
- `CHANGELOG.md`.

## 12. Cold-eyes loop log

Rows live in `../reviews/UTA-0181-replacement-folder-loop-log.md`.

## 13. Resource cost

- **Memory:** one decoded replacement is `width × height × 4` bytes, at most
  256 MiB at `MAX_TEXTURE_EDGE`, held while its material is made.
  `bakeMaterials` makes at most `IN_FLIGHT` materials at once, so that many
  can be held together.
- **Time:** each bake reads and hashes every PNG in its counted folders.
  SHA-256 runs at hundreds of MB/s, so it is small beside a bake; no cache of
  digests is added.
- **New dependency:** `stb_image.h`, vendored (§ 4.3).

## 14. Migration / compatibility

`BAKER_REVISION` and the name's tag both change, so every bundle re-bakes
once, as on any baker change. Old recipes parse unchanged. The bundle format
is unchanged: a replacement is an ordinary material.
