# Atkinson Hyperlegible — vendored

The typeface the map launcher writes in (`UTA-0184`). The Braille Institute
drew it for readers with low vision: letters that are easily mistaken for each
other, such as I, l and 1, differ more than in most typefaces.

A font has no build system, so `docs/standards/dependency-acquisition.md` § 2
question 4 vendors it.

## Upstream

- **Repository:** <https://github.com/google/fonts>, `ofl/atkinsonhyperlegible/`
- **Commit:** `5e5a3e04a1af8effa6e5708e4e963a49faff93ab`
- **Retrieved:** 2026-12-23

Nothing in the build reads this record, so whether the copy is stale is asked
by hand.

### What landed, and its checksum

    7fb917c89019896d0b52ee84b7cbb3304c18cb90b19a62f5e32712bd23e97669  AtkinsonHyperlegible-Regular.ttf
    5a3b0c8cc8ca545155150b4512a1fa248298df121c50d6557e651e61fbdab92f  AtkinsonHyperlegible-Bold.ttf
    f32d22b3908fcad2c86a74000614ec22e6a7f66ea7e867e616026a27aebdc143  OFL.txt

## Licence

SIL Open Font License 1.1, in `OFL.txt`. A program under any licence may
carry the font where the notice travels with it, so `cmake/Install.cmake`
puts `OFL.txt` in the release archive.

## How it is used

`cmake/EmbedBytes.cmake` turns each file into a header at build time, so the
launcher needs no font file beside it.
