# cgltf — vendored

`cgltf.h`, the binary glTF reader wrapped by `src/umodel/Model.h` for
rigid models (UTA-0489). It ships as a single header, so there is no
library build to fetch. The copy here pins it.

## Upstream

- **Repository** <https://github.com/jkuhlmann/cgltf>
- **Release** v1.15, as recorded in the supplied `VERSION`

### What landed, and its checksum

    e378a21c084bf1f288bb799de827bb26906efb024255f1ecf1705ea13f11c6ec  cgltf.h
    f619925f80ef862497aaf8e8155ef218fa6a2190055129523ca3df9119a9ba95  LICENSE
    ce6eadbdfc34ffc365c4c4b340b4b5015faae828ca5be79963e55e8deea49729  VERSION

## Licence

MIT. The upstream grant is in `LICENSE` beside the header.

## How it is compiled

Only `src/umodel/Cgltf.cpp` defines `CGLTF_IMPLEMENTATION`. It supplies
checked numeric conversions. The reader parses bytes in memory and
never asks cgltf to open a path. Embedded PNG and JPEG pictures use a
private copy of the existing stb_image decoder, keeping the baker's
PNG-only build separate.
