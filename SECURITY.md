# Security policy — UT_Ants

UT_Ants reads files it did not write: Unreal Tournament maps and packages,
including maps downloaded from anywhere, and recipes and pictures other
people share. It opens no network connection.
`~/.claude/standards/security.md` owns what a trust boundary is; this file
is what an outside reader needs.

## Trust boundaries

- **UT packages and maps** (`.unr`, `.u`, `.utx`, `.uax`, `.umx`), read by
  the baker and the tools. Every count and index is checked against the
  bytes present before it is used, and a bad file is refused, never trusted
  ([UTA-0003](docs/specs/UTA-0003-package-container.md) INV-1 and INV-2).
- **Baked bundles** (`.utab`), read by the game and the tools. The same
  rule, and a texture level may claim at most 255 times its stored bytes
  ([UTA-0008](docs/specs/UTA-0008-bundle-container-and-origin.md) INV-1,
  INV-2 and § 13).
- **Recipes**, which come from other people. Read as text only; a recipe
  opens no path it names and every value is bounded
  ([UTA-0113](docs/specs/UTA-0113-recipe-format.md)).
- **Replacement pictures** (PNG) from the player's disk. Only PNG is
  decoded, and its size is checked before it is
  ([UTA-0181](docs/specs/UTA-0181-replacement-folder.md) INV-5).
- **Names printed to a terminal.** A name read from any of the files above
  is escaped before it reaches standard error or the log, so it cannot
  carry a terminal control sequence there.

## Supported versions

Before 1.0, only the latest release and `main` get security fixes.

## Reporting a vulnerability

Report it privately through GitHub: on this repository's **Security** tab,
choose **Report a vulnerability**. The report stays private between you and
the maintainer. Please do not open a public issue for it.
