// Png.h says what grades this.
//
// The single translation unit that instantiates stb_image.
// third_party/stb/README.md records the commit, why the copy is vendored, and
// the switches set below.

#include "umat/Png.h"

#include "ubundle/Bundle.h"

#include <climits>
#include <cstdint>
#include <memory>
#include <string>

// PNG only: nothing else is read, and every other decoder is attack surface.
#define STBI_ONLY_PNG
// No FILE-taking entry point: the caller reads the file through core/FileSystem.h.
#define STBI_NO_STDIO
// No float paths. HDR and linear conversion are the only code calling the
// maths library, which the baker may not (docs/design.md, Determinism).
#define STBI_NO_HDR
#define STBI_NO_LINEAR
// STBI_ASSERT is left as stb's assert (UTA-0533): a no-op in a release build,
// where a malformed file returns null and never aborts the bake, and live in a
// debug or sanitizer build, so a fuzzer can find an assert a file reaches.
// STBI_MAX_DIMENSIONS is left at stb's default on purpose: lowered to the
// texture edge cap, stbi_info would refuse an oversize header as unreadable,
// and decodePng's own check below says why it is refused.
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

namespace uta::umat {

namespace {

Error malformed(const std::string& what) {
    const char* const reason = stbi_failure_reason();
    return Error(ErrorCode::MalformedData,
                 "PNG: " + what + (reason != nullptr ? std::string(": ") + reason : std::string()));
}

} // namespace

Result<Image> decodePng(std::span<const std::byte> bytes) {
    if (bytes.empty() || bytes.size() > static_cast<std::size_t>(INT_MAX))
        return std::unexpected(Error(ErrorCode::MalformedData, "PNG: empty, or too large to read"));
    const auto* const data = reinterpret_cast<const stbi_uc*>(bytes.data());
    const int length = static_cast<int>(bytes.size());

    int width = 0, height = 0, channels = 0;
    if (stbi_info_from_memory(data, length, &width, &height, &channels) == 0)
        return std::unexpected(malformed("not a readable PNG"));
    constexpr int LIMIT = static_cast<int>(ubundle::MAX_TEXTURE_EDGE);
    if (width <= 0 || height <= 0 || width > LIMIT || height > LIMIT)
        return std::unexpected(Error(ErrorCode::InvalidArgument,
                                     "PNG: " + std::to_string(width) + "x" + std::to_string(height) +
                                         " is outside 1 to " + std::to_string(LIMIT) + " a side"));

    constexpr int RGBA = 4;
    const std::unique_ptr<stbi_uc, void (*)(void*)> pixels(
        stbi_load_from_memory(data, length, &width, &height, &channels, RGBA), &stbi_image_free);
    if (pixels == nullptr) return std::unexpected(malformed("does not decode"));

    Image out{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height), RGBA, {}};
    const std::size_t size = std::size_t{out.width} * out.height * RGBA;
    const auto* const first = reinterpret_cast<const std::byte*>(pixels.get());
    out.pixels.assign(first, first + size);
    return out;
}

} // namespace uta::umat
