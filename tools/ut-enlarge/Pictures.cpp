#include "Pictures.h"

#include "core/Ascii.h"
#include "core/FileSystem.h"
#include "ubake/Bake.h"
#include "umat/Enlarge.h"
#include "umat/Png.h"
#include "umat/Resolve.h"
#include "umat/Wrap.h"
#include "upkg/Properties.h"
#include "ut-ants/Png.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <new>
#include <span>
#include <system_error>
#include <variant>
#include <vector>

namespace uta::tools::texture_enlarge {
namespace {

constexpr unsigned BORDER = 16;
constexpr unsigned RGBA = 4;
constexpr unsigned ALPHA = 3;

// UTA-0107: flood in distance order on the repeating picture. A tied pixel
// takes the first solid colour reached, so filling cannot introduce blended colours.
void fillTransparent(umat::Image& image, const std::vector<std::byte>& mask) {
    std::vector<bool> filled(mask.size());
    std::vector<std::size_t> frontier;
    frontier.reserve(mask.size());
    for (std::size_t i = 0; i < mask.size(); ++i)
        if (mask[i] != std::byte{0}) {
            filled[i] = true;
            frontier.push_back(i);
        }
    for (std::size_t at = 0; at < frontier.size(); ++at) {
        const std::size_t pixel = frontier[at];
        const auto x = static_cast<std::int64_t>(pixel % image.width);
        const auto y = static_cast<std::int64_t>(pixel / image.width);
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                const auto next = umat::detail::wrap(y + dy, image.height) * image.width +
                                  umat::detail::wrap(x + dx, image.width);
                if (filled[next]) continue;
                filled[next] = true;
                std::copy_n(image.pixels.data() + pixel * RGBA, ALPHA, image.pixels.data() + next * RGBA);
                frontier.push_back(next);
            }
    }
}

} // namespace

Result<upkg::Palette> paletteOf(const TextureSource& source, const upkg::PackageResolver& resolver) {
    UTA_TRY(const auto props, upkg::readProperties(*source.holder, *source.entry));
    upkg::ObjectReference palette;
    for (const auto& prop : props) {
        const auto name = source.holder->name(prop.nameIndex).value_or("");
        if (equalsIgnoringAsciiCase(name, "Format"))
            return std::unexpected(Error(ErrorCode::InvalidArgument, "only palettised textures are supported"));
        if (equalsIgnoringAsciiCase(name, "Palette"))
            if (const auto* ref = std::get_if<upkg::ObjectReference>(&prop.value)) palette = *ref;
    }
    if (palette.kind() != upkg::ObjectReferenceKind::Null) {
        UTA_TRY(const auto found, ubake::detail::resolveTexture(*source.holder, "", palette, resolver));
        if (found.entry) return upkg::readPalette(*found.holder, *found.entry);
    }
    return std::unexpected(Error(ErrorCode::NotFound, "could not find its palette"));
}

Result<Picture> stagePicture(const upkg::Mip& mip, const upkg::Palette& palette, bool masked,
                             const std::filesystem::path& input) try {
    UTA_TRY(auto image, umat::resolve(mip, palette, false));
    Picture picture{image.width, image.height, {}};
    if (masked) {
        picture.mask.reserve(mip.pixels.size());
        for (const auto index : mip.pixels) picture.mask.push_back(index == std::byte{0} ? std::byte{0} : std::byte{255});
        fillTransparent(image, picture.mask);
    }
    umat::Image padded{image.width + 2 * BORDER, image.height + 2 * BORDER, RGBA, {}};
    padded.pixels.resize(std::size_t{padded.width} * padded.height * RGBA);
    for (unsigned y = 0; y < padded.height; ++y)
        for (unsigned x = 0; x < padded.width; ++x) {
            const auto from = umat::detail::wrap(std::int64_t{y} - BORDER, image.height) * image.width +
                              umat::detail::wrap(std::int64_t{x} - BORDER, image.width);
            const auto to = std::size_t{y} * padded.width + x;
            std::copy_n(image.pixels.data() + from * RGBA, RGBA, padded.pixels.data() + to * RGBA);
        }
    UTA_TRY(const auto bytes, client::encodePng(padded.pixels, padded.width, padded.height));
    UTA_CHECK(fs::writeFileAtomically(input, bytes));
    return picture;
} catch (const std::bad_alloc&) {
    return std::unexpected(Error(ErrorCode::OutOfMemory, "could not allocate the padded picture"));
}

Result<std::vector<std::byte>> finishPicture(const Picture& picture, unsigned scale,
                                             const std::filesystem::path& output, JobSystem& jobs) try {
    const unsigned paddedWidth = (picture.width + 2 * BORDER) * scale;
    const unsigned paddedHeight = (picture.height + 2 * BORDER) * scale;
    std::error_code error;
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(output, error)))
        return std::unexpected(Error(ErrorCode::NotFound, "enlarger did not write a regular PNG file"));
    // UTA-0107: cap the exact read and check IHDR before the decoder allocates pixels.
    constexpr std::size_t PNG_WIDTH_OFFSET = 16, PNG_HEIGHT_OFFSET = 20;
    constexpr std::size_t HEADER_OVERHEAD = 64 * 1024;
    const std::size_t maxBytes = std::size_t{paddedWidth} * paddedHeight * 9 + HEADER_OVERHEAD;
    const auto fileSize = std::filesystem::file_size(output, error);
    if (error || fileSize < PNG_HEIGHT_OFFSET + 4 || fileSize > maxBytes)
        return std::unexpected(Error(ErrorCode::MalformedData, "enlarger wrote an invalid PNG size"));
    UTA_TRY(auto* const opened, fs::detail::openForReading(output));
    const auto close = [](std::FILE* handle) { std::fclose(handle); };
    const std::unique_ptr<std::FILE, decltype(close)> file(opened, close);
    std::vector<std::byte> bytes(static_cast<std::size_t>(fileSize));
    if (std::fread(bytes.data(), 1, bytes.size(), file.get()) != bytes.size() ||
        std::fgetc(file.get()) != EOF || std::ferror(file.get()))
        return std::unexpected(Error(ErrorCode::IoFailure, "could not read the complete enlarger PNG"));
    const auto dimension = [&](std::size_t offset) {
        std::uint32_t value = 0;
        for (const auto unit : std::span(bytes).subspan(offset, 4))
            value = (value << 8) | std::to_integer<std::uint32_t>(unit);
        return value;
    };
    if (dimension(PNG_WIDTH_OFFSET) != paddedWidth || dimension(PNG_HEIGHT_OFFSET) != paddedHeight)
        return std::unexpected(Error(ErrorCode::MalformedData, "enlarger PNG has the wrong dimensions"));
    UTA_TRY(const auto enlarged, umat::decodePng(bytes));
    if (enlarged.width != paddedWidth || enlarged.height != paddedHeight)
        return std::unexpected(Error(ErrorCode::MalformedData, "decoded PNG has the wrong dimensions"));

    const unsigned width = picture.width * scale, height = picture.height * scale;
    const unsigned border = BORDER * scale;
    std::vector<std::byte> pixels(std::size_t{width} * height * RGBA);
    umat::Image mask;
    const unsigned maskScale = scale == 3 ? 4 : scale;
    if (!picture.mask.empty()) {
        // UTA-0107: the classic filter wraps on its own and offers 2x and 4x.
        // For 3x, sample the closest 4x mask texel at each 3x pixel centre.
        umat::Image alpha{picture.width, picture.height, RGBA, {}};
        alpha.pixels.resize(picture.mask.size() * RGBA);
        for (std::size_t i = 0; i < picture.mask.size(); ++i) alpha.pixels[i * RGBA + ALPHA] = picture.mask[i];
        UTA_TRY(mask, umat::enlarge(alpha, maskScale, jobs));
    }
    for (unsigned y = 0; y < height; ++y) {
        const auto from = (std::size_t{y + border} * paddedWidth + border) * RGBA;
        auto* row = pixels.data() + std::size_t{y} * width * RGBA;
        std::copy_n(enlarged.pixels.data() + from, std::size_t{width} * RGBA, row);
        for (unsigned x = 0; x < width; ++x) {
            std::byte alpha{255};
            if (!mask.pixels.empty()) {
                const auto my = (y * maskScale + maskScale / 2) / scale;
                const auto mx = (x * maskScale + maskScale / 2) / scale;
                alpha = mask.pixels[(std::size_t{my} * mask.width + mx) * RGBA + ALPHA] >= std::byte{128}
                    ? std::byte{255} : std::byte{0};
            }
            row[x * RGBA + ALPHA] = alpha;
        }
    }
    return client::encodePng(pixels, width, height);
} catch (const std::bad_alloc&) {
    return std::unexpected(Error(ErrorCode::OutOfMemory, "could not allocate the cropped picture"));
}

} // namespace uta::tools::texture_enlarge
