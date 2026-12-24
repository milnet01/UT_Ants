// A bundle's materials on the GPU -- Materials.h.

#include "urender/Materials.h"

#include "urender/FineRelief.h"

#include "core/Log.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <format>
#include <map>
#include <numeric>
#include <span>
#include <string_view>

namespace uta::urender {

namespace {

/// One texture about to be uploaded: its image description and its bytes,
/// every mip level one after another.
struct Source {
    ImageDesc desc;
    std::span<const std::byte> bytes;
    std::vector<VkDeviceSize> levelSizes;
};

/// The built-in maps, one texel each and uncompressed. Base is neutral grey,
/// or magenta -- the conventional colour of something missing -- when a
/// developer asks to see what the bake could not make (UTA-0177); normal is
/// flat; roughness is umat's default baseRoughness, 191 (UTA-0455); height is
/// zero.
constexpr std::array<std::byte, 4> DEFAULT_BASE{std::byte{128}, std::byte{128}, std::byte{128}, std::byte{255}};
constexpr std::array<std::byte, 4> MISSING_BASE{std::byte{255}, std::byte{0}, std::byte{255}, std::byte{255}};
constexpr std::array<std::byte, 4> DEFAULT_NORMAL{std::byte{128}, std::byte{128}, std::byte{255}, std::byte{255}};
constexpr std::array<std::byte, 4> DEFAULT_ROUGH{std::byte{191}, std::byte{191}, std::byte{191}, std::byte{255}};
constexpr std::array<std::byte, 4> DEFAULT_HEIGHT{std::byte{0}, std::byte{0}, std::byte{0}, std::byte{255}};

constexpr VkImageUsageFlags SAMPLED = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

/// stagingLayout's rounding of each start (Materials.h).
constexpr VkDeviceSize STAGING_ALIGNMENT = 16;

Source defaultSource(std::span<const std::byte, 4> texel, VkFormat format) {
    Source source;
    source.desc = {format, 1, 1, 1, SAMPLED};
    source.bytes = texel;
    source.levelSizes = {4};
    return source;
}

/// SS 4.5's table: colour maps through an _SRGB format, so the sampler
/// returns linear (SS 4.10); everything else UNORM.
VkFormat formatOf(ubundle::BlockFormat format, bool colour) noexcept {
    switch (format) {
    case ubundle::BlockFormat::BC4: return VK_FORMAT_BC4_UNORM_BLOCK;
    case ubundle::BlockFormat::BC5: return VK_FORMAT_BC5_UNORM_BLOCK;
    default: return colour ? VK_FORMAT_BC7_SRGB_BLOCK : VK_FORMAT_BC7_UNORM_BLOCK;
    }
}

Result<Source> compressedSource(const ubundle::CompressedTexture& texture, bool colour) {
    // The mip count as ubundle::read checks it, since a bundle built in memory
    // skips read: 0 levels makes no image, and 32 or more shifts a width past
    // its bits (review-code 2026-10-15).
    const auto levelsAllowed = static_cast<std::uint32_t>(std::bit_width(std::max(texture.width, texture.height)));
    if (texture.width == 0 || texture.height == 0 || texture.mipCount == 0 || texture.mipCount > levelsAllowed
        || ubundle::expectedBlockBytes(texture) != texture.blocks.size()) {
        return fail(ErrorCode::InvalidArgument,
                    std::format("TEXS entry '{}' holds {} bytes, which is not what its {}x{} and {} mip levels need",
                                texture.name, texture.blocks.size(), texture.width, texture.height,
                                texture.mipCount));
    }
    Source source;
    source.desc = {formatOf(texture.format, colour), texture.width, texture.height, texture.mipCount, SAMPLED};
    source.bytes = texture.blocks;
    for (std::uint32_t level = 0; level < texture.mipCount; ++level) {
        const std::uint64_t w = std::max<std::uint32_t>(1u, texture.width >> level);
        const std::uint64_t h = std::max<std::uint32_t>(1u, texture.height >> level);
        source.levelSizes.push_back((w + 3) / 4 * ((h + 3) / 4) * ubundle::bytesPerBlock(texture.format));
    }
    return source;
}

/// One kind of look a MATS record may carry: every entry, and each record's
/// first entry or gpu::NONE. byRecord holds exactly one entry per MATS
/// record, since upload reads it by record position. entries is never
/// empty: a binding holds at least one.
template <typename Entry>
struct LookTable {
    std::vector<Entry> entries;
    std::vector<std::uint32_t> byRecord;
};

/// UTA-0263 SS 4.2: each flame look's eight entries, in MATS order. A look
/// stays reachable even where its maps are missing, since a FLAM record
/// names the MATS record and not the material drawn.
LookTable<gpu::FlameRampEntry> flameRamps(const ubundle::Bundle& bundle) {
    LookTable<gpu::FlameRampEntry> ramps;
    if (bundle.materials) {
        for (const ubundle::MaterialRecord& record : *bundle.materials) {
            std::uint32_t ramp = gpu::NONE;
            if (record.flame) {
                ramp = static_cast<std::uint32_t>(ramps.entries.size());
                for (const auto& [r, g, b] : record.flame->ramp) ramps.entries.push_back({r, g, b, 0.0f});
            }
            ramps.byRecord.push_back(ramp);
        }
    }
    if (ramps.entries.empty()) ramps.entries.push_back({});
    return ramps;
}

/// UTA-0105 SS 4.4: each liquid look, in MATS order, its settings as floats.
/// `places` holds the LIQUID_PLACE_* of those that have one, by id.
LookTable<gpu::Liquid> liquidLooks(const ubundle::Bundle& bundle,
                                   const std::unordered_map<std::string, std::uint32_t>& places) {
    LookTable<gpu::Liquid> liquids;
    if (bundle.materials) {
        for (const ubundle::MaterialRecord& record : *bundle.materials) {
            if (!record.liquid) {
                liquids.byRecord.push_back(gpu::NONE);
                continue;
            }
            const ubundle::LiquidLook& look = *record.liquid;
            gpu::Liquid liquid{};
            liquid.kind = static_cast<std::uint32_t>(look.kind);
            liquid.panning = look.panning;
            liquid.amplitude = look.amplitude;
            liquid.frequency = look.frequency;
            liquid.pan = {static_cast<float>(look.pan[0]), static_cast<float>(look.pan[1])};
            liquid.size = {static_cast<float>(look.size[0]), static_cast<float>(look.size[1])};
            liquid.bump = {static_cast<float>(look.bump[0]), static_cast<float>(look.bump[1]),
                           static_cast<float>(look.bump[2]), static_cast<float>(look.moveIce)};
            for (std::size_t i = 0; i < look.ramp.size(); ++i)
                liquid.ramp[i] = {look.ramp[i][0], look.ramp[i][1], look.ramp[i][2], 0.0f};
            const auto place = places.find(record.id);
            liquid.place = place != places.end() ? place->second : gpu::LIQUID_PLACE_NONE;
            liquids.byRecord.push_back(static_cast<std::uint32_t>(liquids.entries.size()));
            liquids.entries.push_back(liquid);
        }
    }
    if (liquids.entries.empty()) liquids.entries.push_back({});
    return liquids;
}

/// A fire look's sparks as ufire takes them.
std::vector<ufire::Spark> sparksOf(const ubundle::FireLook& look) {
    std::vector<ufire::Spark> sparks;
    for (const ubundle::FireSpark& spark : look.sparks)
        sparks.push_back(
            {spark.type, spark.heat, spark.x, spark.y, spark.byteA, spark.byteB, spark.byteC, spark.byteD});
    return sparks;
}

/// UTA-0286 SS 4.4: a fire look's simulation, run PRIME_STEPS before its
/// first picture is taken.
ufire::Fire primedFire(const ubundle::FireLook& look) {
    ufire::Fire fire(look.size[0], look.size[1], sparksOf(look),
                     {.renderHeat = look.renderHeat, .rising = look.rising == 1, .sparksLimit = look.sparksLimit},
                     ufire::Turning::Model);
    for (int step = 0; step < ufire::PRIME_STEPS; ++step) fire.step();
    return fire;
}

/// A picture of one level as a texture to upload.
Source plainSource(VkFormat format, std::uint32_t width, std::uint32_t height, std::span<const std::byte> picture) {
    Source source;
    source.desc = {format, width, height, 1, SAMPLED};
    source.bytes = picture;
    source.levelSizes = {picture.size()};
    return source;
}

/// UTA-0290: two steps' heat as fire.glsl reads them, this step's in red and
/// the one before's in green.
void heatPair(std::span<const std::uint8_t> now, std::span<const std::uint8_t> before, std::span<std::byte> pair) {
    for (std::size_t i = 0; i < now.size(); ++i) {
        pair[i * 2] = std::byte{now[i]};
        pair[i * 2 + 1] = std::byte{before[i]};
    }
}

/// A fire's three textures, in the order everything that finds them by index
/// counts on: its picture, its heat pair, its palette. fire.glsl draws from the
/// last two (UTA-0290); the picture stays for a far view, a shadow's holes and
/// whatever else reads a material's base. `pictures` holds their bytes.
void addFireSources(const ubundle::FireLook& look, const ufire::Fire& fire, std::vector<Source>& sources,
                    std::vector<std::vector<std::byte>>& pictures) {
    const std::span<const std::uint8_t> heat = fire.heat();
    const auto add = [&](VkFormat format, std::uint32_t width, std::uint32_t height, std::vector<std::byte> bytes) {
        sources.push_back(plainSource(format, width, height, pictures.emplace_back(std::move(bytes))));
    };
    std::vector<std::byte> picture(heat.size() * 4);
    ufire::colour(heat, look.palette, look.masked == 1, picture);
    add(VK_FORMAT_R8G8B8A8_SRGB, look.size[0], look.size[1], std::move(picture));
    std::vector<std::byte> pair(heat.size() * 2);
    heatPair(heat, heat, pair);
    add(VK_FORMAT_R8G8_UNORM, look.size[0], look.size[1], std::move(pair));
    std::array<std::uint8_t, 256> everyHeat{};
    std::iota(everyHeat.begin(), everyHeat.end(), std::uint8_t{0});
    std::vector<std::byte> palette(everyHeat.size() * 4);
    ufire::colour(everyHeat, look.palette, false, palette);
    add(VK_FORMAT_R8G8B8A8_SRGB, 256, 1, std::move(palette));
}

/// The bytes one step of a fire of `texels` takes in its staging buffer: its
/// picture, then its heat pair, rounded up to a copy's alignment.
VkDeviceSize fireStagingShare(VkDeviceSize texels) noexcept { return texels * 4 + (texels * 2 + 3) / 4 * 4; }

/// The maps one MATS record has of its own, as indices into the texture
/// array; gpu::NONE where it has none.
struct OwnMaps {
    std::uint32_t base = gpu::NONE, normal = gpu::NONE, rough = gpu::NONE, height = gpu::NONE, emit = gpu::NONE,
                  glass = gpu::NONE, detail = gpu::NONE;
    std::array<float, 2> detailRepeats{0, 0};
};

/// UTA-0275: detail repeats per repeat of the surface's texture, from the two
/// pictures' sizes in the original, before any upscale; {0, 0} where either
/// is missing or has no size.
std::array<float, 2> detailRepeatsOf(
    const std::unordered_map<std::string_view, const ubundle::CompressedTexture*>& byName, const std::string& id) {
    const auto picture = byName.find(std::format("{}:base", id));
    const auto grain = byName.find(std::format("{}:detail", id));
    if (picture == byName.end() || grain == byName.end() || grain->second->sourceWidth == 0
        || grain->second->sourceHeight == 0)
        return {0, 0};
    return {float(picture->second->sourceWidth) / float(grain->second->sourceWidth),
            float(picture->second->sourceHeight) / float(grain->second->sourceHeight)};
}

/// A MATS record's gpu::Material: the defaults, with each map of its own in
/// place of the default's. A fire look's record keeps the defaults' parallax,
/// tiling, pane and detiling.
gpu::Material materialOf(const gpu::Material& defaults, const OwnMaps& maps, const ubundle::MaterialRecord& record,
                         std::uint32_t flame, std::uint32_t liquid, bool detile) {
    gpu::Material material = defaults;
    if (maps.base != gpu::NONE) material.base = maps.base;
    if (maps.normal != gpu::NONE) material.normal = maps.normal;
    if (maps.rough != gpu::NONE) material.rough = maps.rough;
    if (maps.height != gpu::NONE) material.height = maps.height;
    material.emit = maps.emit;
    material.glass = maps.glass;
    material.detail = maps.detail;
    material.detailRepeats = maps.detailRepeats;
    material.metallic = record.metallic ? 1u : 0u;
    material.flame = flame;
    material.liquid = liquid;
    if (!record.fire) {
        material.parallaxDepth = record.parallaxDepth;
        material.tileKind = static_cast<std::uint32_t>(record.tileKind);
        material.pane = record.pane ? 1u : 0u;
        material.detile = detile ? 1u : 0u;
    } else {
        material.fireHeat = maps.base + 1; // addFireSources' order
        material.fireRate = static_cast<float>(ufire::stepsPerSecond(record.fire->maxFrameRate));
        material.fireBits = (record.fire->rising == 1 ? gpu::FIRE_RISING : 0u)
                            | (record.fire->masked == 1 ? gpu::FIRE_MASKED : 0u)
                            | (ufire::electric(sparksOf(*record.fire)) ? gpu::FIRE_ELECTRIC : 0u);
    }
    return material;
}

} // namespace

std::unordered_set<std::string> widelyRepeated(const ubundle::Bundle& bundle) {
    std::unordered_set<std::string> wide;
    // A Wet liquid's sheet is judged whole: the bake cuts a sea into
    // triangles far smaller than a repeat (MH-()mG-TheBoat-V2mini-BP's, a
    // sixteenth), and a liquid is one flat sheet, never a sign or a trim.
    std::unordered_set<std::string_view> wet;
    if (bundle.materials)
        for (const ubundle::MaterialRecord& record : *bundle.materials)
            if (record.liquid && record.liquid->kind == ubundle::LiquidKind::Wet) wet.insert(record.id);
    const auto scan = [&](const ubundle::Geometry& geometry) {
        for (const ubundle::GeometryBatch& batch : geometry.batches) {
            if (batch.material.empty() || wide.contains(batch.material)) continue;
            const bool whole = wet.contains(batch.material);
            std::array<float, 2> low{INFINITY, INFINITY};
            std::array<float, 2> high{-INFINITY, -INFINITY};
            const std::uint32_t end = batch.firstIndex + batch.indexCount;
            for (std::uint32_t i = batch.firstIndex; i + 3 <= end && i + 3 <= geometry.indices.size(); i += 3) {
                if (!whole) {
                    low = {INFINITY, INFINITY};
                    high = {-INFINITY, -INFINITY};
                }
                for (std::uint32_t corner = 0; corner < 3; ++corner) {
                    const std::uint32_t vertex = geometry.indices[i + corner];
                    if (vertex >= geometry.vertices.size()) continue;
                    const ubundle::GeometryVertex& at = geometry.vertices[vertex];
                    low = {std::min(low[0], at.u), std::min(low[1], at.v)};
                    high = {std::max(high[0], at.u), std::max(high[1], at.v)};
                }
                if (high[0] - low[0] >= DETILE_MIN_REPEATS && high[1] - low[1] >= DETILE_MIN_REPEATS) {
                    wide.insert(batch.material);
                    break;
                }
            }
        }
    };
    if (bundle.geometry) scan(*bundle.geometry);
    if (bundle.movers)
        for (const ubundle::MoverShape& mover : *bundle.movers) scan(mover.geometry);
    return wide;
}

/// What this reads from the bundle, Frame.cpp's shapeOf samples too.
Result<MaterialSet> MaterialSet::upload(Gpu& gpu, const ubundle::Bundle& bundle, bool showMissing,
                                        const std::unordered_map<std::string, std::uint32_t>& places) {
    MaterialSet set;

    std::vector<Source> sources;
    sources.push_back(defaultSource(showMissing ? MISSING_BASE : DEFAULT_BASE, VK_FORMAT_R8G8B8A8_SRGB));
    sources.push_back(defaultSource(DEFAULT_NORMAL, VK_FORMAT_R8G8B8A8_UNORM));
    sources.push_back(defaultSource(DEFAULT_ROUGH, VK_FORMAT_R8G8B8A8_UNORM));
    sources.push_back(defaultSource(DEFAULT_HEIGHT, VK_FORMAT_R8G8B8A8_UNORM));
    // UTA-0054: gpu::FINE_RELIEF_TEXTURE; its bytes outlive the staging copy below.
    const std::vector<std::byte> relief = fineRelief();
    Source shared;
    shared.desc = {VK_FORMAT_R8G8_UNORM, FINE_RELIEF_SIZE, FINE_RELIEF_SIZE, FINE_RELIEF_MIPS, SAMPLED};
    shared.bytes = relief;
    for (std::uint32_t side = FINE_RELIEF_SIZE; side > 0; side /= 2)
        shared.levelSizes.push_back(VkDeviceSize{side} * side * 2);
    sources.push_back(std::move(shared));
    const gpu::Material defaults{.base = 0, .normal = 1, .rough = 2, .height = 3, .emit = gpu::NONE,
                                 .metallic = 0, .parallaxDepth = 0, .flame = gpu::NONE, .liquid = gpu::NONE,
                                 .glass = gpu::NONE, .detail = gpu::NONE, .detailRepeats = {0, 0},
                                 .tileKind = 0, .pane = 0, .detile = 0, .fireHeat = gpu::NONE, .fireRate = 0,
                                 .fireBits = 0};
    const std::unordered_set<std::string> wide = widelyRepeated(bundle);

    std::unordered_map<std::string_view, const ubundle::CompressedTexture*> byName;
    if (bundle.textures)
        for (const ubundle::CompressedTexture& texture : *bundle.textures) byName.emplace(texture.name, &texture);

    std::vector<gpu::Material> records{defaults};
    std::unordered_map<std::string_view, std::uint32_t> uploaded; // TEXS name -> texture index
    const auto mapIndex = [&](const std::string& id, std::string_view map, bool colour)
        -> Result<std::uint32_t> {
        const std::string name = std::format("{}:{}", id, map);
        const auto found = byName.find(name);
        if (found == byName.end()) return gpu::NONE;
        if (const auto done = uploaded.find(found->first); done != uploaded.end()) return done->second;
        UTA_TRY(Source source, compressedSource(*found->second, colour));
        const auto index = static_cast<std::uint32_t>(sources.size());
        sources.push_back(std::move(source));
        uploaded.emplace(found->first, index);
        return index;
    };

    LookTable<gpu::FlameRampEntry> ramps = flameRamps(bundle);
    set.rampByRecord_ = std::move(ramps.byRecord);
    const LookTable<gpu::Liquid> liquids = liquidLooks(bundle, places);
    const std::vector<std::uint32_t>& liquidByRecord = liquids.byRecord;

    // UTA-0286 SS 4.4: each fire look's primed picture, uploaded beside the
    // maps; its bytes outlive the staging copy below.
    std::vector<std::vector<std::byte>> firePictures;
    VkDeviceSize fireStagingBytes = 0;
    // UTA-0451: each uploaded roughness map's bc4Floor, by texture index.
    std::unordered_map<std::uint32_t, std::uint8_t> roughFloors;

    if (bundle.materials) {
        for (std::size_t m = 0; m < bundle.materials->size(); ++m) {
            const ubundle::MaterialRecord& record = (*bundle.materials)[m];
            // UTA-0286 SS 4.4: a fire look draws its replayed picture over the
            // defaults, so the maps the bake made from its still are never
            // drawn and are not uploaded (UTA-0401).
            const auto stillMap = [&](std::string_view map, bool colour) -> Result<std::uint32_t> {
                if (record.fire) return gpu::NONE;
                return mapIndex(record.id, map, colour);
            };
            OwnMaps maps;
            UTA_TRY(maps.base, stillMap("base", true));
            UTA_TRY(maps.normal, stillMap("normal", false));
            UTA_TRY(maps.rough, stillMap("rough", false));
            if (maps.rough != gpu::NONE && !roughFloors.contains(maps.rough))
                roughFloors.emplace(maps.rough, bc4Floor(*byName.at(std::format("{}:rough", record.id))));
            UTA_TRY(maps.height, stillMap("height", false));
            UTA_TRY(maps.emit, stillMap("emit", true));
            UTA_TRY(maps.glass, mapIndex(record.id, "glass", false));   // UTA-0270
            UTA_TRY(maps.detail, mapIndex(record.id, "detail", false)); // UTA-0275
            if (maps.detail != gpu::NONE) maps.detailRepeats = detailRepeatsOf(byName, record.id);
            if (record.fire) {
                const ubundle::FireLook& look = *record.fire;
                // UTA-0286 SS 4.2's size refusal, as ubundle::read checks it,
                // since a bundle built in memory skips read (UTA-0545).
                for (const std::uint16_t side : look.size)
                    if (side == 0 || side > ubundle::FIRE_SIZE_MAX)
                        return fail(ErrorCode::InvalidArgument,
                                    std::format("MATS record '{}' has a fire look {}x{}, not 1 to {} a side",
                                                record.id, look.size[0], look.size[1], ubundle::FIRE_SIZE_MAX));
                const ufire::Fire fire = primedFire(look);
                maps.base = static_cast<std::uint32_t>(sources.size());
                addFireSources(look, fire, sources, firePictures);
                set.fires_.push_back({.texture = maps.base, .primed = fire, .fire = fire, .palette = look.palette,
                                      .masked = look.masked == 1,
                                      .stepsPerSecond = ufire::stepsPerSecond(look.maxFrameRate),
                                      .stagingOffset = fireStagingBytes});
                fireStagingBytes += fireStagingShare(fire.heat().size());
            } else if (maps.base == gpu::NONE && maps.normal == gpu::NONE && maps.rough == gpu::NONE
                       && maps.height == gpu::NONE && maps.emit == gpu::NONE && maps.glass == gpu::NONE
                       && maps.detail == gpu::NONE) {
                // UTA-0545: any map of its own makes it a material, emit, glass
                // and detail included, so none is uploaded and never drawn.
                // SS 6: ubundle does not check the pairing, so the renderer must.
                UTA_LOG(logRender, LogLevel::Warning,
                        "material '{}' has no TEXS maps; the default material stands in", record.id);
                set.byId_.emplace(record.id, DEFAULT_MATERIAL);
                set.reported_.insert(record.id);
                continue;
            }
            set.byId_.emplace(record.id, static_cast<std::uint32_t>(records.size()));
            records.push_back(materialOf(defaults, maps, record, set.rampByRecord_[m], liquidByRecord[m],
                                         wide.contains(record.id)));
        }
    }

    // -- Images, bound into blocks of their memory type ------------------------
    // UTA-0545: as many blocks of a type as maxMemoryAllocationSize needs.
    std::vector<ImageNeed> needs;
    set.textures_.reserve(sources.size());
    for (const Source& source : sources) {
        UTA_TRY(Image image, Image::createUnbound(gpu, source.desc));
        VkMemoryRequirements need{};
        vkGetImageMemoryRequirements(gpu.device(), image.handle(), &need);
        UTA_TRY(const std::uint32_t type, gpu.memoryType(need.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT));
        needs.push_back({type, need.size, need.alignment});
        set.textures_.push_back(std::move(image));
    }
    UTA_TRY(const BlockPlan plan, planBlocks(needs, gpu.maxAllocation()));
    for (const BlockPlan::Block& block : plan.blocks) {
        UTA_TRY(MemoryBlock memory, MemoryBlock::allocate(gpu, block.size, block.type));
        set.blocks_.push_back(std::move(memory));
    }
    for (std::size_t i = 0; i < sources.size(); ++i)
        UTA_CHECK(set.textures_[i].bind(set.blocks_[plan.placements[i].block].handle(), plan.placements[i].offset));

    // -- Their contents, through staging buffers ------------------------------
    // UTA-0545: one per run of textures that fits maxMemoryAllocationSize.
    std::vector<std::size_t> sizes;
    sizes.reserve(sources.size());
    for (const Source& source : sources) sizes.push_back(source.bytes.size());
    UTA_TRY(const auto runs, stagingRuns(sizes, gpu.maxAllocation()));
    for (const auto& [first, end] : runs) {
        const StagingLayout layout = stagingLayout(std::vector<std::size_t>(
            sizes.begin() + static_cast<std::ptrdiff_t>(first), sizes.begin() + static_cast<std::ptrdiff_t>(end)));
        UTA_TRY(Buffer staging,
                Buffer::create(gpu, layout.total, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, BufferMemory::HostWrite));
        for (std::size_t i = first; i < end; ++i)
            std::memcpy(staging.mapped() + layout.starts[i - first], sources[i].bytes.data(), sources[i].bytes.size());
        UTA_CHECK(gpu.run([&](VkCommandBuffer commands) {
            for (std::size_t i = first; i < end; ++i) {
                Image& image = set.textures_[i];
                image.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
                VkDeviceSize offset = layout.starts[i - first];
                std::vector<VkBufferImageCopy> copies;
                for (std::uint32_t level = 0; level < sources[i].desc.mipLevels; ++level) {
                    VkBufferImageCopy copy{};
                    copy.bufferOffset = offset;
                    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
                    copy.imageExtent = {std::max(1u, sources[i].desc.width >> level),
                                        std::max(1u, sources[i].desc.height >> level), 1};
                    copies.push_back(copy);
                    offset += sources[i].levelSizes[level];
                }
                vkCmdCopyBufferToImage(commands, staging.handle(), image.handle(),
                                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<std::uint32_t>(copies.size()),
                                       copies.data());
                image.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
        }));
    }

    if (fireStagingBytes != 0) {
        for (Buffer& staging : set.fireStaging_) { // braced: UTA_TRY is three statements
            UTA_TRY(staging,
                    Buffer::create(gpu, fireStagingBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, BufferMemory::HostWrite));
        }
    }
    // UTA-0273 SS 4.1: the liquids water.glsl's waterReflects takes, Wet or
    // Wave, on a material with no flame look, which scene.frag draws as flame.
    set.waterByIndex_.reserve(records.size());
    for (const gpu::Material& record : records)
        set.waterByIndex_.push_back(record.liquid != gpu::NONE && record.flame == gpu::NONE
                                    && liquids.entries[record.liquid].kind
                                           != static_cast<std::uint32_t>(ubundle::LiquidKind::Ice));
    // UTA-0451: a metal, or a roughness map below umat's default. A material on
    // the built-in map (none of its own, or a fire's) is not glossy.
    set.glossyByIndex_.reserve(records.size());
    std::size_t glossyCount = 0;
    for (const gpu::Material& record : records) {
        const auto floor = roughFloors.find(record.rough);
        const bool glossy =
            record.metallic != 0 || (floor != roughFloors.end() && floor->second < GLOSSY_BELOW);
        set.glossyByIndex_.push_back(glossy);
        glossyCount += glossy ? 1 : 0;
    }
    UTA_LOG(logRender, LogLevel::Info, "{} of {} materials draw with highlights", glossyCount, records.size());
    UTA_TRY(set.records_, Buffer::upload(gpu, std::as_bytes(std::span(records)), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
    UTA_TRY(set.ramps_,
            Buffer::upload(gpu, std::as_bytes(std::span(ramps.entries)), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
    UTA_TRY(set.liquids_,
            Buffer::upload(gpu, std::as_bytes(std::span(liquids.entries)), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
    return set;
}

StagingLayout stagingLayout(const std::vector<std::size_t>& sizes) {
    StagingLayout layout;
    layout.starts.reserve(sizes.size());
    for (const std::size_t size : sizes) {
        layout.total = (layout.total + STAGING_ALIGNMENT - 1) / STAGING_ALIGNMENT * STAGING_ALIGNMENT;
        layout.starts.push_back(layout.total);
        layout.total += size;
    }
    return layout;
}

Result<std::vector<std::pair<std::size_t, std::size_t>>> stagingRuns(const std::vector<std::size_t>& sizes,
                                                                   VkDeviceSize maxAllocation) {
    std::vector<std::pair<std::size_t, std::size_t>> runs;
    std::size_t first = 0;
    VkDeviceSize total = 0; // the open run's stagingLayout total
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        if (sizes[i] > maxAllocation)
            return fail(ErrorCode::OutOfMemory, std::format("a texture of {} bytes is more than the {} one staging "
                                                            "buffer may hold",
                                                            sizes[i], maxAllocation));
        const VkDeviceSize start = (total + STAGING_ALIGNMENT - 1) / STAGING_ALIGNMENT * STAGING_ALIGNMENT;
        if (i > first && start + sizes[i] > maxAllocation) {
            runs.emplace_back(first, i);
            first = i;
            total = sizes[i];
        } else {
            total = start + sizes[i];
        }
    }
    if (first < sizes.size()) runs.emplace_back(first, sizes.size());
    return runs;
}

Result<BlockPlan> planBlocks(std::span<const ImageNeed> images, VkDeviceSize maxAllocation) {
    BlockPlan plan;
    std::map<std::uint32_t, std::size_t> open; // memory type -> the block still taking images
    for (const ImageNeed& image : images) {
        if (image.size > maxAllocation)
            return fail(ErrorCode::OutOfMemory,
                        std::format("an image of {} bytes is more than the {} one allocation may hold", image.size,
                                    maxAllocation));
        if (const auto found = open.find(image.type); found != open.end()) {
            BlockPlan::Block& block = plan.blocks[found->second];
            const VkDeviceSize offset = (block.size + image.alignment - 1) / image.alignment * image.alignment;
            if (offset + image.size <= maxAllocation) {
                plan.placements.push_back({found->second, offset});
                block.size = offset + image.size;
                continue;
            }
        }
        open[image.type] = plan.blocks.size();
        plan.placements.push_back({plan.blocks.size(), 0});
        plan.blocks.push_back({image.type, image.size});
    }
    return plan;
}

std::uint8_t bc4Floor(const ubundle::CompressedTexture& texture) noexcept {
    if (texture.format != ubundle::BlockFormat::BC4) return 0;
    constexpr std::size_t BLOCK_BYTES = 8;
    const std::size_t blocks =
        std::size_t{(texture.width + 3u) / 4u} * std::size_t{(texture.height + 3u) / 4u};
    if (blocks == 0 || texture.blocks.size() < blocks * BLOCK_BYTES) return 0;
    std::uint8_t lowest = 255;
    for (std::size_t b = 0; b < blocks; ++b) {
        const std::byte* block = texture.blocks.data() + b * BLOCK_BYTES;
        const auto red0 = std::to_integer<std::uint8_t>(block[0]);
        const auto red1 = std::to_integer<std::uint8_t>(block[1]);
        // red0 > red1: red0, red1 and six values between. Otherwise red0, red1,
        // four between, and index 6 decodes to 0 (index 7 to 255).
        if (red0 > red1) {
            lowest = std::min(lowest, red1);
            continue;
        }
        lowest = std::min(lowest, red0);
        std::uint64_t indices = 0;
        for (std::size_t i = 0; i < 6; ++i)
            indices |= std::uint64_t{std::to_integer<std::uint8_t>(block[2 + i])} << (8 * i);
        for (std::size_t texel = 0; texel < 16; ++texel)
            if (((indices >> (3 * texel)) & 7u) == 6u) return 0;
    }
    return lowest;
}

void MaterialSet::advanceFires(double seconds, bool pinned, std::size_t slot) {
    // A light time that is not finite reads as 0, as the flames' clock does.
    const double clock = std::isfinite(seconds) && seconds > 0 ? seconds : 0;
    for (FireReplay& replay : fires_) {
        double steps = std::floor(clock * replay.stepsPerSecond);
        if (pinned) steps = std::min(steps, static_cast<double>(FIRE_PINNED_STEP_LIMIT));
        const auto target = static_cast<std::uint64_t>(steps);
        if (target == replay.stepsRun) continue;
        if (target < replay.stepsRun) {
            replay.fire = replay.primed;
            replay.before.assign(replay.fire.heat().begin(), replay.fire.heat().end());
            replay.stepsRun = 0;
        }
        std::uint64_t due = target - replay.stepsRun;
        if (!pinned) due = std::min(due, FIRE_CATCH_UP_STEPS);
        for (; due > 0; --due) {
            // UTA-0290: the last step's start is what its picture moves from.
            if (due == 1) replay.before.assign(replay.fire.heat().begin(), replay.fire.heat().end());
            replay.fire.step();
        }
        replay.stepsRun = target; // what the cap left unrun counts as run
        const std::size_t bytes = replay.fire.heat().size() * 4;
        ufire::colour(replay.fire.heat(), replay.palette, replay.masked,
                      std::span(fireStaging_[slot].mapped() + replay.stagingOffset, bytes));
        heatPair(replay.fire.heat(), replay.before,
                 std::span(fireStaging_[slot].mapped() + replay.stagingOffset + bytes, bytes / 2));
        replay.changed = true;
    }
}

void MaterialSet::recordFireUploads(VkCommandBuffer commands, std::size_t slot) {
    for (FireReplay& replay : fires_) {
        if (!replay.changed) continue;
        const auto copyTo = [&](Image& image, VkDeviceSize offset) {
            // reaction.vert takes a liquid's colour from its picture.
            constexpr VkPipelineStageFlags2 VERTEX = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT;
            image.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VERTEX);
            VkBufferImageCopy copy{};
            copy.bufferOffset = offset;
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.imageExtent = {replay.fire.width(), replay.fire.height(), 1};
            vkCmdCopyBufferToImage(commands, fireStaging_[slot].handle(), image.handle(),
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
            image.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VERTEX);
        };
        // addFireSources' order: the picture, then its heat pair.
        copyTo(textures_[replay.texture], replay.stagingOffset);
        copyTo(textures_[replay.texture + 1], replay.stagingOffset + replay.fire.heat().size() * 4);
        replay.changed = false;
    }
}

std::uint32_t MaterialSet::rampOf(std::uint32_t record) const noexcept {
    return record < rampByRecord_.size() ? rampByRecord_[record] : gpu::NONE;
}

bool MaterialSet::isWater(std::uint32_t index) const noexcept {
    return index < waterByIndex_.size() && waterByIndex_[index];
}

bool MaterialSet::isGlossy(std::uint32_t index) const noexcept {
    return index < glossyByIndex_.size() && glossyByIndex_[index];
}

std::uint32_t MaterialSet::find(const std::string& id) const {
    const auto found = byId_.find(id);
    return found == byId_.end() ? gpu::NONE : found->second;
}

std::uint32_t MaterialSet::indexOf(const std::string& id) {
    if (id.empty()) return DEFAULT_MATERIAL;
    if (const auto found = byId_.find(id); found != byId_.end()) return found->second;
    if (reported_.insert(id).second)
        UTA_LOG(logRender, LogLevel::Warning, "a batch names material '{}', which MATS does not carry; the default "
                                              "material stands in",
                id);
    return DEFAULT_MATERIAL;
}

} // namespace uta::urender
