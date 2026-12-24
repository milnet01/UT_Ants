// The TEXS section: block-compressed textures --
// docs/specs/UTA-0052-texture-memory-budget.md SS 4.3, INV-1 to INV-3.

#include "Sections.h"

#include <lz4.h>
#include <lz4hc.h>

#include <algorithm>
#include <bit>
#include <string>

namespace uta::ubundle {
namespace detail {
namespace {

/// UTA-0052 SS 4.3: a u32 length for an empty name, one u8 format, four u16
/// dimensions, one u8 mipCount, and one level's u8 codec and u32 length.
constexpr std::uint64_t MIN_TEXTURE = 19;

/// How one mip level's bytes are stored -- UTA-0052 SS 4.3, UTA-0512.
enum class LevelCodec : std::uint8_t { Stored = 0, Lz4 = 1 };

/// A level is kept LZ4-compressed only when that saves at least this share of
/// its bytes, in percent; below it the decode costs more than the read saves
/// (DOOM_Ants' DOOM-0632, whose figure this is).
constexpr std::uint64_t MIN_SAVING_PERCENT = 5;

/// The most bytes an LZ4 block decodes to per byte it stores. A sequence's
/// token and offset take three bytes and yield at most nineteen; each further
/// length byte adds at most 255; a literal costs its own byte. So no block
/// beats 255 to 1, and a level needing more than this many times its stored
/// bytes is refused before it is sized (UTA-0530).
constexpr std::uint64_t LZ4_MAX_RATIO = 255;

/// Calls `visit` with the bytes each stored level occupies, base first, as a
/// u64 -- SS 4.3's sum, term by term. Levels are consecutive halvings floored
/// at one, written as a halving rather than as `width >> level` because
/// mipCount is a u8 and a shift of 32 or more is undefined.
template <class Visit> void forEachLevelSize(const CompressedTexture& texture, Visit&& visit) {
    const std::uint64_t perBlock = bytesPerBlock(texture.format);
    std::uint32_t width = texture.width;
    std::uint32_t height = texture.height;
    for (std::uint32_t level = 0; level < texture.mipCount; ++level) {
        visit(static_cast<std::uint64_t>((width + 3) / 4) * ((height + 3) / 4) * perBlock);
        width = width > 1 ? width / 2 : 1;
        height = height > 1 ? height / 2 : 1;
    }
}

static_assert(std::uint64_t{MAX_TEXTURE_EDGE / 4} * (MAX_TEXTURE_EDGE / 4) * bytesPerBlock(BlockFormat::BC7)
              <= UINT32_MAX);

/// The bytes each stored level occupies, base first. Only called on a texture
/// INV-2 has passed, whose MAX_TEXTURE_EDGE cap holds a level to 64 MiB (the
/// assert above), so each fits a u32.
[[nodiscard]] std::vector<std::uint32_t> levelSizes(const CompressedTexture& texture) {
    std::vector<std::uint32_t> sizes;
    forEachLevelSize(texture, [&sizes](std::uint64_t size) { sizes.push_back(static_cast<std::uint32_t>(size)); });
    return sizes;
}

[[nodiscard]] constexpr bool isPowerOfTwo(std::uint32_t value) noexcept {
    return value != 0 && (value & (value - 1)) == 0;
}

/// UTA-0052's INV-2 -- every dimension rule, applied before a payload byte is
/// read.
///
/// The source clauses have no other grader anywhere. sourceWidth and
/// sourceHeight are read by nothing in this library: they exist so the upscale
/// cap stays auditable after a bake, so INV-1's length arithmetic never
/// touches them and a bundle carrying nonsense there would decode cleanly
/// under every other rule.
[[nodiscard]] Result<void> validateTextureFields(const CompressedTexture& texture) {
    const auto code = ErrorCode::MalformedData;

    const std::string range = " is not a power of two in [1, " + std::to_string(MAX_TEXTURE_EDGE) + "]";
    if (!isPowerOfTwo(texture.width) || texture.width > MAX_TEXTURE_EDGE)
        return fail(code, "TEXS: width " + std::to_string(texture.width) + range);
    if (!isPowerOfTwo(texture.height) || texture.height > MAX_TEXTURE_EDGE)
        return fail(code, "TEXS: height " + std::to_string(texture.height) + range);

    // log2(max(width, height)) + 1, which for a power of two is exactly its
    // bit width. A mipCount past this walks the level loop off the payload.
    const std::uint32_t longest = texture.width > texture.height ? texture.width : texture.height;
    const std::uint32_t maxLevels = static_cast<std::uint32_t>(std::bit_width(longest));
    if (texture.mipCount < 1 || texture.mipCount > maxLevels)
        return fail(code, "TEXS: mipCount " + std::to_string(texture.mipCount)
                              + " is outside [1, " + std::to_string(maxLevels) + "]");

    // Not merely a validity rule: `width % sourceWidth` below divides by this,
    // so without the check a zero is undefined behaviour rather than a wrong
    // answer. Measured -- deleting it turns the dimension case into a
    // numerical exception rather than a refusal.
    if (texture.sourceWidth == 0 || texture.sourceHeight == 0)
        return fail(code, "TEXS: a source dimension is zero, so the upscale factor is not derivable");

    // Exact, equal in both axes, a power of two, and within the cap. Without
    // these a sourceWidth larger than width yields a factor of 0 under
    // integer division -- the fields would then exist and record nothing,
    // which is the one thing they are stored for.
    if (texture.width % texture.sourceWidth != 0 || texture.height % texture.sourceHeight != 0)
        return fail(code, "TEXS: the stored dimensions are not an exact multiple of the source");
    const std::uint32_t factorX = texture.width / texture.sourceWidth;
    const std::uint32_t factorY = texture.height / texture.sourceHeight;
    if (factorX != factorY)
        return fail(code, "TEXS: the two axes disagree about the upscale factor");
    // isPowerOfTwo here is IMPLIED by the two checks above and no fixture can
    // reach it: the divisors of a power of two are powers of two, so a width
    // that is one and a source that divides it exactly give a factor that is
    // one too. It states INV-2 literally rather than leaving a reader to
    // re-derive that, and it is named here so its untestability reads as
    // redundancy rather than as a gap in the tests. The CAP beside it is live.
    if (!isPowerOfTwo(factorX) || factorX > MAX_UPSCALE_FACTOR)
        return fail(code, "TEXS: upscale factor " + std::to_string(factorX)
                              + " is not a power of two in [1, "
                              + std::to_string(MAX_UPSCALE_FACTOR) + "]");

    return {};
}

/// One CompressedTexture -- UTA-0052 SS 4.3.
///
/// ORDER IS THE RULE HERE. The dimension checks (that item's INV-2) run
/// BEFORE the block run is read, and the length check (INV-1) immediately
/// after it. Neither subsumes the other: a zero width makes INV-1's expected
/// product zero, so a zero-length payload satisfies it, and only a dimension
/// check can refuse that texture.
[[nodiscard]] Result<CompressedTexture> readCompressedTexture(Cursor& cursor) {
    CompressedTexture texture;
    UTA_TRY(texture.name, readString(cursor));

    // INV-3, and never defaulted to a value. bytesPerBlock returns 16 for
    // everything that is not BC4, so an undefined byte reaching it grades the
    // wrong arithmetic: a payload sized for 16 bytes per block then satisfies
    // INV-1 and the texture decodes as a format that does not exist.
    UTA_TRY(const std::uint8_t format, cursor.readU8());
    if (format > static_cast<std::uint8_t>(BlockFormat::BC7))
        return fail(ErrorCode::MalformedData,
                    "TEXS: block format " + std::to_string(format) + " is not 0, 1 or 2");
    texture.format = static_cast<BlockFormat>(format);

    UTA_TRY(texture.width, cursor.readU16());
    UTA_TRY(texture.height, cursor.readU16());
    UTA_TRY(texture.sourceWidth, cursor.readU16());
    UTA_TRY(texture.sourceHeight, cursor.readU16());
    UTA_TRY(texture.mipCount, cursor.readU8());
    UTA_CHECK(validateTextureFields(texture));

    // Each level's codec, stored length and stored bytes first, then its
    // decode (UTA-0512). A stored level holds exactly SS 4.3's bytes for it; an
    // LZ4 level must decode to exactly that many. Either way the level's length
    // comes from the dimensions, never from the file, so INV-1 holds level by
    // level and the decoded run cannot be any other length. The run is sized
    // once, from the levels whose stored bytes are known to be in the section
    // (UTA-0008 INV-2), never from the dimensions alone: growing it a level at
    // a time zero-filled and copied it as it grew (UTA-0582). The first
    // refusal is held until the levels before it have decoded, so a texture
    // with two faults reports the one a level-by-level read meets first.
    struct Level {
        std::size_t size = 0;
        bool isStored = false;
        std::span<const std::byte> stored;
    };
    const std::vector<std::uint32_t> sizes = levelSizes(texture);
    std::vector<Level> levels;
    levels.reserve(sizes.size());
    Result<void> refusal;
    std::size_t total = 0;
    const auto where = [&texture](std::size_t level) {
        return "TEXS: texture '" + texture.name + "' level " + std::to_string(level);
    };
    for (std::size_t level = 0; level < sizes.size() && refusal; ++level) {
        refusal = [&]() -> Result<void> {
            const std::uint32_t size = sizes[level];
            UTA_TRY(const std::uint8_t codec, cursor.readU8());
            UTA_TRY(const std::uint32_t storedBytes, cursor.readU32());
            UTA_TRY(const std::span<const std::byte> stored, cursor.readBytes(storedBytes));
            if (codec > static_cast<std::uint8_t>(LevelCodec::Lz4))
                return fail(ErrorCode::MalformedData,
                            where(level) + " has codec " + std::to_string(codec) + ", not 0 or 1");
            const bool isStored = codec == static_cast<std::uint8_t>(LevelCodec::Stored);
            // Both refusals come before the run is sized (UTA-0008 INV-2): a stored level
            // must hold exactly its bytes (INV-1), and an LZ4 level cannot decode
            // to more than LZ4_MAX_RATIO bytes per byte it stores, so a few stored
            // bytes never claim a level of many megabytes (UTA-0530).
            if (isStored && storedBytes != size)
                return fail(ErrorCode::MalformedData, where(level) + " stores " + std::to_string(storedBytes)
                                                          + " bytes; its dimensions require " + std::to_string(size));
            // UTA-0718: nor does one store more than LZ4's worst case, which also
            // keeps the length within the int the decoder takes.
            if (!isStored && storedBytes > size + size / 255 + 16)
                return fail(ErrorCode::MalformedData, where(level) + " stores " + std::to_string(storedBytes)
                                                          + " LZ4 bytes, more than its " + std::to_string(size)
                                                          + " could need");
            if (!isStored && static_cast<std::uint64_t>(size) > static_cast<std::uint64_t>(storedBytes) * LZ4_MAX_RATIO)
                return fail(ErrorCode::MalformedData,
                            where(level) + " needs " + std::to_string(size) + " bytes, and its "
                                + std::to_string(storedBytes) + " LZ4 bytes can decode to at most "
                                + std::to_string(LZ4_MAX_RATIO) + " times that");
            levels.push_back({size, isStored, stored});
            total += size;
            return {};
        }();
    }

    texture.blocks.resize(total);
    std::size_t offset = 0;
    for (std::size_t level = 0; level < levels.size(); ++level) {
        const Level& run = levels[level];
        std::byte* const into = texture.blocks.data() + offset;
        if (run.isStored) {
            std::copy(run.stored.begin(), run.stored.end(), into);
        } else {
            // Decoded into the texture's own memory, never into a mapped
            // staging buffer: LZ4 reads back what it writes, and staging is
            // write-combined (DOOM-0632).
            const int decoded = LZ4_decompress_safe(reinterpret_cast<const char*>(run.stored.data()),
                                                    reinterpret_cast<char*>(into), static_cast<int>(run.stored.size()),
                                                    static_cast<int>(run.size));
            if (decoded != static_cast<int>(run.size))
                return fail(ErrorCode::MalformedData,
                            where(level) + "'s LZ4 bytes do not decode to the " + std::to_string(run.size)
                                + " its dimensions require");
        }
        offset += run.size;
    }
    UTA_CHECK(std::move(refusal));

    return texture;
}

/// One CompressedTexture, each level LZ4-HC-compressed where that saves
/// MIN_SAVING_PERCENT -- UTA-0512. HC is deterministic, so a texture writes
/// the same bytes on every compiler and every run.
void putCompressedTexture(Sink& sink, const CompressedTexture& texture) {
    sink.putString(texture.name);
    sink.putU8(static_cast<std::uint8_t>(texture.format));
    sink.putU16(texture.width);
    sink.putU16(texture.height);
    sink.putU16(texture.sourceWidth);
    sink.putU16(texture.sourceHeight);
    sink.putU8(texture.mipCount);

    std::vector<char> packed;
    std::size_t offset = 0;
    for (const std::uint32_t size : levelSizes(texture)) {
        const std::span<const std::byte> level(texture.blocks.data() + offset, size);
        offset += size;
        packed.resize(static_cast<std::size_t>(LZ4_compressBound(static_cast<int>(size))));
        const int written = LZ4_compress_HC(reinterpret_cast<const char*>(level.data()), packed.data(),
                                            static_cast<int>(size), static_cast<int>(packed.size()),
                                            LZ4HC_CLEVEL_DEFAULT);
        const bool smaller = written > 0
                             && static_cast<std::uint64_t>(written) * 100
                                    <= static_cast<std::uint64_t>(size) * (100 - MIN_SAVING_PERCENT);
        if (smaller) {
            sink.putU8(static_cast<std::uint8_t>(LevelCodec::Lz4));
            sink.putCount(static_cast<std::size_t>(written));
            sink.append(std::as_bytes(std::span<const char>(packed.data(), static_cast<std::size_t>(written))));
        } else {
            sink.putU8(static_cast<std::uint8_t>(LevelCodec::Stored));
            sink.putCount(size);
            sink.append(level);
        }
    }
}

} // namespace

Result<std::vector<CompressedTexture>> readTextures(Cursor& cursor) {
    return readVector<CompressedTexture>(cursor, MIN_TEXTURE, "textures", readCompressedTexture);
}

Result<void> validateTextures(const std::vector<CompressedTexture>& textures, ErrorCode code) {
    for (const CompressedTexture& texture : textures) {
        if (static_cast<std::uint8_t>(texture.format) > static_cast<std::uint8_t>(BlockFormat::BC7))
            return fail(code, "TEXS: texture '" + texture.name + "' has a block format that is not 0, 1 or 2");
        if (auto fields = validateTextureFields(texture); !fields)
            return fail(code, "texture '" + texture.name + "': " + std::string(fields.error().message()));
        if (texture.blocks.size() != expectedBlockBytes(texture))
            return fail(code, "TEXS: texture '" + texture.name + "' holds " + std::to_string(texture.blocks.size())
                                  + " block bytes; its own dimensions require "
                                  + std::to_string(expectedBlockBytes(texture)));
    }
    return {};
}

Result<std::vector<std::byte>> encodeTextures(const std::vector<CompressedTexture>& textures) {
    Sink sink;
    sink.putVector(textures, putCompressedTexture);
    return std::move(sink).finish("TEXS");
}

} // namespace detail

std::uint64_t expectedBlockBytes(const CompressedTexture& texture) noexcept {
    // Zero for a combination the format does not permit. UTA-0052's INV-2
    // refuses every one of those before this is reached on the read path, so
    // the zero is a floor for a hand-built structure rather than a state a
    // decoded texture can be in.
    if (texture.width == 0 || texture.height == 0 || texture.mipCount == 0) return 0;

    // Summed in u64: this function is public and a caller need not have
    // passed INV-2 first.
    std::uint64_t total = 0;
    detail::forEachLevelSize(texture, [&total](std::uint64_t size) { total += size; });
    return total;
}

} // namespace uta::ubundle
