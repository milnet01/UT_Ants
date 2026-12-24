#include "ubake/TextureCache.h"

#include "core/FileSystem.h"
#include "core/Sha256.h"
#include "ubake/Name.h"
#include "ubundle/Bundle.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace uta::ubake {
namespace {

/// Bumped when the file's own layout changes. What the material holds is
/// bakerVersion()'s, inside the key.
constexpr std::uint32_t FILE_VERSION = 2;
constexpr std::array<char, 4> MAGIC = {'U', 'T', 'A', 'T'};

/// Whether `path`, `depth` directories below the cache's, is a name pathOf
/// gives: 64 hex digits and ".tex", in the directory its first two digits name.
/// trim removes nothing else, so other files under the directory are safe.
bool isEntry(const std::filesystem::path& path, int depth) {
    const std::string name = path.filename().string();
    constexpr std::size_t DIGITS = 64;
    return depth == 1 && name.size() == DIGITS + 4 && name.ends_with(".tex")
           && std::ranges::all_of(name.substr(0, DIGITS),
                                  [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); })
           && path.parent_path().filename() == name.substr(0, 2);
}

/// Whether `path` is an entry's half-written copy, as writeFileAtomically names
/// one -- left behind where the bake was killed.
bool isHalfWritten(const std::filesystem::path& path, int depth) {
    const std::string name = path.filename().string();
    const std::size_t end = name.find(".tmp-");
    return end != std::string::npos && isEntry(path.parent_path() / name.substr(0, end), depth);
}

void addU32(Sha256& hash, std::uint32_t value) {
    std::array<std::byte, 4> bytes{};
    for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<std::byte>(value >> (8 * i));
    hash.add(bytes);
}

void addText(Sha256& hash, std::string_view text) {
    addU32(hash, static_cast<std::uint32_t>(text.size()));
    hash.add(std::as_bytes(std::span(text.data(), text.size())));
}

/// Little-endian writer and bounds-checked reader for the file below.
struct Writer {
    std::vector<std::byte> bytes;
    void u8(std::uint8_t value) { bytes.push_back(static_cast<std::byte>(value)); }
    void u16(std::uint16_t value) {
        u8(static_cast<std::uint8_t>(value));
        u8(static_cast<std::uint8_t>(value >> 8));
    }
    void u32(std::uint32_t value) {
        for (int i = 0; i < 4; ++i) u8(static_cast<std::uint8_t>(value >> (8 * i)));
    }
    void raw(std::span<const std::byte> data) { bytes.insert(bytes.end(), data.begin(), data.end()); }
};

struct Reader {
    std::span<const std::byte> bytes;
    std::size_t at = 0;
    bool ok = true;
    std::span<const std::byte> raw(std::size_t count) {
        if (!ok || bytes.size() - at < count) {
            ok = false;
            return {};
        }
        const auto out = bytes.subspan(at, count);
        at += count;
        return out;
    }
    std::uint32_t le(std::size_t count) {
        const auto data = raw(count);
        std::uint32_t value = 0;
        for (std::size_t i = 0; i < data.size(); ++i) value |= std::to_integer<std::uint32_t>(data[i]) << (8 * i);
        return value;
    }
    std::uint8_t u8() { return static_cast<std::uint8_t>(le(1)); }
    std::uint16_t u16() { return static_cast<std::uint16_t>(le(2)); }
    std::uint32_t u32() { return le(4); }
    std::string text() {
        const auto data = raw(u32());
        std::string out(data.size(), '\0');
        if (!data.empty()) std::memcpy(out.data(), data.data(), data.size());
        return out;
    }
};

void writeText(Writer& out, std::string_view text) {
    out.u32(static_cast<std::uint32_t>(text.size()));
    out.raw(std::as_bytes(std::span(text.data(), text.size())));
}

std::vector<std::byte> encode(const TextureCacheKey& key, const umat::Material& material) {
    Writer out;
    out.raw(std::as_bytes(std::span(MAGIC)));
    out.u32(FILE_VERSION);
    out.raw(key);
    writeText(out, material.id);
    out.u8(material.metallic ? 1 : 0);
    out.u8(material.parallaxDepth);
    out.u32(static_cast<std::uint32_t>(material.maps.size()));
    for (const ubundle::CompressedTexture& map : material.maps) {
        writeText(out, map.name);
        out.u8(static_cast<std::uint8_t>(map.format));
        out.u16(map.width);
        out.u16(map.height);
        out.u16(map.sourceWidth);
        out.u16(map.sourceHeight);
        out.u8(map.mipCount);
        out.u32(static_cast<std::uint32_t>(map.blocks.size()));
        out.raw(map.blocks);
    }
    out.raw(sha256(out.bytes));
    return std::move(out.bytes);
}

/// Nothing unless the bytes are those written, which the digest closing the
/// file shows (UTA-0701), every byte reads, the key and id match, and each
/// map's blocks are the size its fields require.
std::optional<umat::Material> decode(std::span<const std::byte> bytes, const TextureCacheKey& key,
                                     std::string_view id) {
    if (bytes.size() < std::tuple_size_v<TextureCacheKey>) return std::nullopt;
    const auto digest = bytes.last(std::tuple_size_v<TextureCacheKey>);
    bytes = bytes.first(bytes.size() - digest.size());
    if (!std::ranges::equal(sha256(bytes), digest)) return std::nullopt;
    Reader in{bytes};
    const auto magic = in.raw(MAGIC.size());
    if (!in.ok || std::memcmp(magic.data(), MAGIC.data(), MAGIC.size()) != 0) return std::nullopt;
    if (in.u32() != FILE_VERSION) return std::nullopt;
    const auto stored = in.raw(key.size());
    if (!in.ok || !std::equal(stored.begin(), stored.end(), key.begin())) return std::nullopt;
    umat::Material material;
    material.id = in.text();
    if (!in.ok || material.id != id) return std::nullopt;
    const std::uint8_t metallic = in.u8();
    if (metallic > 1) return std::nullopt;
    material.metallic = metallic == 1;
    material.parallaxDepth = in.u8();
    const std::uint32_t count = in.u32();
    for (std::uint32_t i = 0; in.ok && i < count; ++i) {
        ubundle::CompressedTexture map;
        map.name = in.text();
        const std::uint8_t format = in.u8();
        if (format > static_cast<std::uint8_t>(ubundle::BlockFormat::BC7)) return std::nullopt;
        map.format = static_cast<ubundle::BlockFormat>(format);
        map.width = in.u16();
        map.height = in.u16();
        map.sourceWidth = in.u16();
        map.sourceHeight = in.u16();
        map.mipCount = in.u8();
        const auto blocks = in.raw(in.u32());
        if (!in.ok) return std::nullopt;
        map.blocks.assign(blocks.begin(), blocks.end());
        const std::uint64_t expected = ubundle::expectedBlockBytes(map);
        if (expected == 0 || expected != map.blocks.size()) return std::nullopt;
        material.maps.push_back(std::move(map));
    }
    if (!in.ok || in.at != bytes.size()) return std::nullopt;
    return material;
}

} // namespace

TextureCacheKey textureCacheKey(std::string_view id, const umat::Image& base,
                                const umat::MaterialSettings& settings) {
    Sha256 hash;
    addText(hash, "ut-ants texture cache");
    addText(hash, bakerVersion());
    addText(hash, id);
    addU32(hash, base.width);
    addU32(hash, base.height);
    addU32(hash, base.channels);
    addU32(hash, static_cast<std::uint32_t>(base.pixels.size()));
    hash.add(base.pixels);
    // Every field umat::generate reads must enter the key, or a changed
    // setting is served an old material. The binding names every field, so a
    // new one does not compile until it is named here too.
    const auto& [requestedUpscale, metallic, baseRoughness, emissive, emissiveThreshold, parallaxDepth] = settings;
    addU32(hash, requestedUpscale);
    addU32(hash, metallic ? 1u : 0u);
    addU32(hash, baseRoughness);
    addU32(hash, emissive ? 1u : 0u);
    addU32(hash, emissiveThreshold);
    addU32(hash, parallaxDepth);
    return hash.finish();
}

TextureCache::TextureCache(std::filesystem::path directory, std::uint64_t capBytes)
    : directory_(std::move(directory)), capBytes_(capBytes) {}

std::filesystem::path TextureCache::pathOf(const TextureCacheKey& key) const {
    const std::string name = detail::hex(key);
    // Two hex digits of fan-out keep any one directory to a few hundred files.
    return directory_ / name.substr(0, 2) / (name + ".tex");
}

std::optional<umat::Material> TextureCache::find(const TextureCacheKey& key, std::string_view id) {
    const std::filesystem::path path = pathOf(key);
    const auto bytes = fs::readFile(path);
    std::optional<umat::Material> material;
    if (bytes.has_value()) material = decode(*bytes, key, id);
    if (!material.has_value()) {
        ++misses_;
        return std::nullopt;
    }
    std::error_code ignored;
    std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now(), ignored);
    ++hits_;
    return material;
}

void TextureCache::store(const TextureCacheKey& key, const umat::Material& material) {
    const std::filesystem::path path = pathOf(key);
    std::error_code ignored;
    std::filesystem::create_directories(path.parent_path(), ignored);
    const std::vector<std::byte> bytes = encode(key, material);
    // A failed write is ignored: the bake already holds the material.
    static_cast<void>(fs::writeFileAtomically(path, bytes));
}

void TextureCache::trim() {
    struct Entry {
        std::filesystem::path path;
        std::filesystem::file_time_type used;
        std::uint64_t size = 0;
    };
    std::vector<Entry> entries;
    std::uint64_t total = 0;
    std::error_code error;
    for (auto it = std::filesystem::recursive_directory_iterator(directory_, error);
         !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error)) {
        // UTA-0718: a day is far longer than any write, so no bake still wants it.
        if (isHalfWritten(it->path(), it.depth())) {
            std::error_code ignored;
            const auto written = it->last_write_time(ignored);
            if (!ignored && written < std::filesystem::file_time_type::clock::now() - std::chrono::hours(24))
                std::filesystem::remove(it->path(), ignored);
            continue;
        }
        if (!it->is_regular_file(error) || !isEntry(it->path(), it.depth())) continue;
        // One error_code each: file_size clears the code on success, which hid
        // a failed time read (review-code 2026-10-15).
        std::error_code timeError, sizeError;
        Entry entry{it->path(), it->last_write_time(timeError), it->file_size(sizeError)};
        if (timeError || sizeError) continue;
        total += entry.size;
        entries.push_back(std::move(entry));
    }
    if (total <= capBytes_) return;
    std::ranges::sort(entries, [](const Entry& a, const Entry& b) { return a.used < b.used; });
    for (const Entry& entry : entries) {
        if (total <= capBytes_) break;
        std::error_code ignored;
        std::filesystem::remove(entry.path, ignored);
        if (!ignored) total -= entry.size; // UTA-0718: still there, still counted
    }
}

} // namespace uta::ubake
