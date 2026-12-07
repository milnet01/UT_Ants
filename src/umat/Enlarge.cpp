// umat -- see Enlarge.h.

#include "umat/Enlarge.h"
#include "umat/ImageChecks.h"
#include "umat/Wrap.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <span>
#include <string>

namespace uta::umat {

namespace {

using detail::Phase;

using detail::wrap;

/// The first source index output index `j` reads at factor `k`:
/// floor((2j + 1 - k) / 2k) - (A - 1), without a division of a negative.
[[nodiscard]] std::int64_t firstTap(std::int64_t j, std::int64_t k) noexcept {
    const std::int64_t whole = j / k;
    const std::int64_t phase = j % k;
    return whole + (2 * phase + 1 < k ? -1 : 0) - (detail::LANCZOS_A - 1);
}

/// A weighted sum back to a byte: round half up, then clamp, because the
/// kernel's negative lobes overshoot at a hard edge.
[[nodiscard]] std::byte rounded(std::int64_t sum) noexcept {
    const std::int64_t value = (sum + detail::WEIGHT_ONE / 2) >> detail::WEIGHT_BITS;
    return static_cast<std::byte>(std::clamp<std::int64_t>(value, 0, 255));
}

} // namespace

Result<Image> enlarge(const Image& rgba, std::uint32_t factor, JobSystem& jobs) {
    const auto code = ErrorCode::InvalidArgument;
    if (rgba.channels != 4)
        return fail(code, "enlarge: the image has " + std::to_string(rgba.channels)
                              + " channels; enlarge takes RGBA");
    if (rgba.width == 0 || rgba.height == 0)
        return fail(code, "enlarge: an image dimension is zero");
    if (rgba.pixels.size() != std::size_t{rgba.width} * rgba.height * 4)
        return fail(code, "enlarge: the image holds " + std::to_string(rgba.pixels.size())
                              + " bytes, which its dimensions do not");
    if (factor == 1) return rgba;

    std::span<const Phase> phases;
    if (factor == 2)
        phases = detail::kWeights2;
    else if (factor == 4)
        phases = detail::kWeights4;
    else
        return fail(code, "enlarge: factor " + std::to_string(factor) + " is not 1, 2 or 4");

    const std::int64_t k = factor;
    const std::int64_t width = rgba.width;
    const std::int64_t height = rgba.height;
    const auto wideWidth = static_cast<std::size_t>(width * k);

    // Horizontal pass, one job per row, each writing only its own row (INV-7).
    Image wide;
    wide.width = static_cast<std::uint32_t>(wideWidth);
    wide.height = rgba.height;
    wide.channels = 4;
    wide.pixels.resize(wideWidth * rgba.height * 4);
    std::size_t threw = jobs.parallelFor(rgba.height, [&](std::size_t row) {
        const std::byte* const in = rgba.pixels.data() + row * rgba.width * 4;
        std::byte* const out = wide.pixels.data() + row * wideWidth * 4;
        for (std::size_t x = 0; x < wideWidth; ++x) {
            const auto j = static_cast<std::int64_t>(x);
            const Phase& weights = phases[x % factor];
            const std::int64_t first = firstTap(j, k);
            for (std::size_t c = 0; c < 4; ++c) {
                std::int64_t sum = 0;
                for (std::size_t t = 0; t < weights.size(); ++t)
                    sum += std::to_integer<std::int64_t>(
                               in[wrap(first + static_cast<std::int64_t>(t), width) * 4 + c])
                           * weights[t];
                out[x * 4 + c] = rounded(sum);
            }
        }
    });

    // Vertical pass over the intermediate, which no job writes.
    Image out;
    out.width = wide.width;
    out.height = static_cast<std::uint32_t>(height * k);
    out.channels = 4;
    out.pixels.resize(wideWidth * out.height * 4);
    threw += jobs.parallelFor(out.height, [&](std::size_t row) {
        const Phase& weights = phases[row % factor];
        const std::int64_t first = firstTap(static_cast<std::int64_t>(row), k);
        std::byte* const dst = out.pixels.data() + row * wideWidth * 4;
        for (std::size_t x = 0; x < wideWidth; ++x) {
            for (std::size_t c = 0; c < 4; ++c) {
                std::int64_t sum = 0;
                for (std::size_t t = 0; t < weights.size(); ++t) {
                    const std::size_t sy = wrap(first + static_cast<std::int64_t>(t), height);
                    sum += std::to_integer<std::int64_t>(wide.pixels[(sy * wideWidth + x) * 4 + c])
                           * weights[t];
                }
                dst[x * 4 + c] = rounded(sum);
            }
        }
    });

    // A partly written image is a wrong material presented as a good one.
    if (threw != 0)
        return fail(ErrorCode::Unknown,
                    "enlarge: " + std::to_string(threw) + " rows threw while filtering");
    return out;
}

namespace {

/// One axis of toPowerOfTwo: `count` lines of `length` RGBA texels, each
/// stretched to `outLength` and tiled. `alongRows` true stretches each row (a
/// line is a row, texels side by side); false stretches each column (a line is
/// a column, texels a whole row apart).
std::vector<std::byte> stretchAxis(const std::vector<std::byte>& in, std::uint32_t length, std::uint32_t outLength,
                                   std::uint32_t count, bool alongRows) {
    std::vector<std::byte> out(std::size_t{outLength} * count * 4);
    const auto index = [alongRows](std::uint32_t along, std::uint32_t line, std::uint32_t lineLength,
                                   std::uint32_t lines) -> std::size_t {
        return alongRows ? (std::size_t{line} * lineLength + along) * 4 : (std::size_t{along} * lines + line) * 4;
    };
    // Fixed point with FRACTION_BITS fraction bits: ONE is 1.0.
    constexpr int FRACTION_BITS = 16;
    constexpr std::int64_t ONE = std::int64_t{1} << FRACTION_BITS;
    for (std::uint32_t j = 0; j < outLength; ++j) {
        // The source position of output texel j's centre, less half a texel.
        const std::int64_t position = (std::int64_t{2 * j + 1} * length * ONE) / (std::int64_t{2} * outLength) - ONE / 2;
        const std::int64_t whole = position >= 0 ? position / ONE : -((-position + ONE - 1) / ONE);
        const std::int64_t fraction = position - whole * ONE;
        const auto a = static_cast<std::uint32_t>(wrap(whole, length));
        const auto b = static_cast<std::uint32_t>(wrap(whole + 1, length));
        for (std::uint32_t line = 0; line < count; ++line)
            for (std::size_t c = 0; c < 4; ++c) {
                const std::int64_t pa = std::to_integer<int>(in[index(a, line, length, count) + c]);
                const std::int64_t pb = std::to_integer<int>(in[index(b, line, length, count) + c]);
                out[index(j, line, outLength, count) + c] =
                    static_cast<std::byte>((pa * (ONE - fraction) + pb * fraction + ONE / 2) >> FRACTION_BITS);
            }
    }
    return out;
}

} // namespace

Result<Image> toPowerOfTwo(const Image& rgba) {
    constexpr std::uint32_t LIMIT = ubundle::MAX_TEXTURE_EDGE;
    if (rgba.channels != 4 || rgba.width == 0 || rgba.height == 0 || rgba.width > LIMIT || rgba.height > LIMIT
        || !detail::holdsRgbaBytes(rgba))
        return fail(ErrorCode::InvalidArgument,
                    "toPowerOfTwo: not a well-formed RGBA image up to " + std::to_string(LIMIT) + " a side");
    const std::uint32_t width = std::bit_ceil(rgba.width), height = std::bit_ceil(rgba.height);
    if (width == rgba.width && height == rgba.height) return rgba;
    // Rows first (width), then columns (height), through an 8-bit image.
    Image out{width, height, 4, {}};
    const std::vector<std::byte> across = stretchAxis(rgba.pixels, rgba.width, width, rgba.height, true);
    out.pixels = stretchAxis(across, rgba.height, height, width, false);
    return out;
}

std::uint32_t replacementFactor(std::uint32_t sourceWidth, std::uint32_t sourceHeight,
                                std::uint32_t replacementWidth, std::uint32_t replacementHeight,
                                std::uint32_t cap) {
    for (std::uint32_t factor = ubundle::MAX_UPSCALE_FACTOR; factor > 1; factor /= 2)
        if (factor <= cap && std::uint64_t{sourceWidth} * factor <= replacementWidth
            && std::uint64_t{sourceHeight} * factor <= replacementHeight)
            return factor;
    return 1;
}

namespace {

/// One axis of `resized`, halving: each output texel is the rounded mean of
/// the two source texels it covers. Same line layout as stretchAxis.
std::vector<std::byte> halveAxis(const std::vector<std::byte>& in, std::uint32_t length, std::uint32_t count,
                                 bool alongRows) {
    const std::uint32_t outLength = length / 2;
    std::vector<std::byte> out(std::size_t{outLength} * count * 4);
    const auto index = [alongRows](std::uint32_t along, std::uint32_t line, std::uint32_t lineLength,
                                   std::uint32_t lines) -> std::size_t {
        return alongRows ? (std::size_t{line} * lineLength + along) * 4 : (std::size_t{along} * lines + line) * 4;
    };
    for (std::uint32_t j = 0; j < outLength; ++j)
        for (std::uint32_t line = 0; line < count; ++line)
            for (std::size_t c = 0; c < 4; ++c) {
                const int a = std::to_integer<int>(in[index(2 * j, line, length, count) + c]);
                const int b = std::to_integer<int>(in[index(2 * j + 1, line, length, count) + c]);
                out[index(j, line, outLength, count) + c] = static_cast<std::byte>((a + b + 1) / 2);
            }
    return out;
}

} // namespace

Result<Image> resized(const Image& rgba, std::uint32_t width, std::uint32_t height) {
    constexpr std::uint32_t LIMIT = ubundle::MAX_TEXTURE_EDGE;
    using detail::isTextureEdge;
    if (rgba.channels != 4 || !isTextureEdge(rgba.width) || !isTextureEdge(rgba.height) || !isTextureEdge(width)
        || !isTextureEdge(height) || !detail::holdsRgbaBytes(rgba))
        return fail(ErrorCode::InvalidArgument,
                    "resized: not a power-of-two RGBA image and size up to " + std::to_string(LIMIT) + " a side");
    Image out = rgba;
    // Rows first (width), then columns (height), as toPowerOfTwo does.
    for (; out.width > width; out.width /= 2) out.pixels = halveAxis(out.pixels, out.width, out.height, true);
    if (out.width < width) {
        out.pixels = stretchAxis(out.pixels, out.width, width, out.height, true);
        out.width = width;
    }
    for (; out.height > height; out.height /= 2) out.pixels = halveAxis(out.pixels, out.height, out.width, false);
    if (out.height < height) {
        out.pixels = stretchAxis(out.pixels, out.height, height, out.width, false);
        out.height = height;
    }
    return out;
}

} // namespace uta::umat
