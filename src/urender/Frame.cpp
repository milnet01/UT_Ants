// The Renderer: its targets, and the frame it draws --
// docs/specs/UTA-0014-vulkan-draw-path.md SS 4.3, SS 4.10 and SS 4.11.
//
// THE FRAME, IN ORDER -- recordFrame's order, one function a stage:
//   fires: UTA-0286's replayed pictures the frame advanced, uploaded;
//   shadow tiles: those this frame's plan says to draw (SS 4.8), each then
//      copied into UTA-0333's quarter-size copy for the haze; then UTA-0339's
//      of the movers in sunlight;
//   0. clustered light culling, a compute pass (SS 4.6);
//   0.5. UTA-0015's fog volume, two compute passes over a froxel grid, from
//      the tier that draws it; the forward pass reads it;
//   1. the forward pass: UTA-0260's depth-only pre-pass of the opaque
//      surfaces, then every opaque, masked and sky batch, writing colour,
//      velocity (zero while Config::writesVelocity is off), emission and depth;
//   1.5. UTA-0293's grass, from the tier that draws it;
//   2. the translucent pass: colour only, depth-tested and not written;
//   2.5. UTA-0263's camera-facing flames, UTA-0291's smoke and sparks above
//      them, UTA-0215's water specks and UTA-0321's coronas;
//   2.75. UTA-0019's stand-in shapes, then UTA-0470's explosions, timed
//      with the flames;
//   3. UTA-0053's emissive bloom: the emission down a chain of half-size
//      levels and back up it;
//   3.5. UTA-0300's meter: the scene shrunk and copied for the host to read;
//   4. the output stage: the bloom added, then exposure and the tone map into
//      the _SRGB target;
//   5. the UI composite seam, after the output stage (SS 4.11 provision 3).
//
// DRAW RETURNS ONCE THE FRAME IS SUBMITTED (UTA-0653), on both paths; readback
// waits for it. The presenting path then presents -- and it acquires before the frame is
// planned, so a frame skipped for an out-of-date surface leaves no shadow tile
// believed drawn (Swapchain.h).

#include "urender/Renderer.h"

#include "urender/Adaptation.h"
#include "urender/BlastLights.h"
#include "urender/Clusters.h"
#include "urender/Device.h"
#include "urender/Fog.h"
#include "urender/Grass.h"
#include "urender/Geometry.h"
#include "urender/Lights.h"
#include "urender/Overlay.h"
#include "urender/Materials.h"
#include "urender/Pipelines.h"
#include "urender/Placement.h"
#include "urender/Probes.h"
#include "urender/LiquidPlaces.h"
#include "urender/OpenSea.h"
#include "urender/Reactions.h"
#include "urender/Refraction.h"
#include "urender/RoomViews.h"
#include "urender/Shadows.h"
#include "urender/SunShadows.h"
#include "urender/Sky.h"
#include "urender/Resources.h"
#include "urender/ShaderTypes.h"
#include "urender/Swapchain.h"
#include "urender/Tiers.h"
#include "urender/Zones.h"

#include "ubundle/Sky.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <format>
#include <iterator>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace uta::urender {

namespace {

constexpr VkFormat HDR_FORMAT = VK_FORMAT_R16G16B16A16_SFLOAT;
/// UTA-0053: FSR 1's input, FXAA's copy of it and EASU's output hold gamma 2.0
/// colour in [0, 1], which ten bits a channel keep finer than the 8-bit output.
/// Half HDR_FORMAT's bytes: on DM-Deck16][ at 3840x2160 and scale 1, FXAA's
/// extra pass cost 0.32 ms over HDR_FORMAT as a plain copy (2026-11-28). A
/// format every Vulkan device draws to and samples.
constexpr VkFormat DISPLAY_FORMAT = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
/// UTA-0054: contact.frag's open share and distance. Every Vulkan device
/// draws to it.
constexpr VkFormat CONTACT_FORMAT = VK_FORMAT_R16G16_SFLOAT;
constexpr VkFormat VELOCITY_FORMAT = VK_FORMAT_R16G16_SFLOAT;
constexpr VkFormat DEPTH_FORMAT = VK_FORMAT_D32_SFLOAT;
/// UTA-0045: down to a 16-pixel footprint for the widest reflected lobe.
constexpr std::uint32_t SCREEN_MIPS = 5;
/// UTA-0333: atlas texels per texel of the haze's copy, on each axis --
/// shadow_reduce.comp's HAZE_SHADOW_STEP, which every tile side is a multiple of.
constexpr std::uint32_t HAZE_SHADOW_STEP = 4;
/// UTA-0299: how many of a level's mirroring batches are asked whether anything
/// hides them; the rest count as seen. No more than Pending::mirrorsAsked's bits.
constexpr std::uint32_t MIRROR_QUERIES = 64;
/// SS 4.10 names it, because a read-back pixel is compared against a literal
/// and B8G8R8A8 would swap two channels of it without failing anything else.
constexpr VkFormat OUTPUT_FORMAT = VK_FORMAT_R8G8B8A8_SRGB;

/// Where each texture sits in the scene set's TEXTURES array, and how many there
/// are. The one place the order is decided: the materials' textures, then
/// UTA-0163's sky faces, UTA-0164's occlusion atlas, UTA-0326's shadow mask, and
/// UTA-0337's sky-layer lights last. An absent texture takes no slot and reads
/// gpu::NONE. upload sizes the array from it, writeDescriptors fills the array in
/// this order, and drawView hands the shaders these indices.
struct TextureSlots {
    std::uint32_t sky = gpu::NONE;
    std::uint32_t occlusion = gpu::NONE;
    std::uint32_t shadowMask = gpu::NONE;
    std::uint32_t mirror = gpu::NONE; ///< UTA-0299's mirrored view
    std::uint32_t contact = gpu::NONE; ///< UTA-0054's contact.frag picture
    std::uint32_t screenDepth = gpu::NONE, previousDepth = gpu::NONE, previousColour = gpu::NONE; ///< UTA-0045
    std::uint32_t firstSkyLayerLight = 0; ///< the lights take [firstSkyLayerLight, count)
    std::uint32_t count = 0;
};

TextureSlots textureSlotsOf(std::size_t materialTextures, bool sky, bool occlusion, bool shadowMask, bool mirror,
                            bool contact, bool screenReflections, std::size_t skyLayerLights) {
    TextureSlots slots;
    auto next = static_cast<std::uint32_t>(materialTextures);
    if (sky) slots.sky = next++;
    if (occlusion) slots.occlusion = next++;
    if (shadowMask) slots.shadowMask = next++;
    if (mirror) slots.mirror = next++;
    if (contact) slots.contact = next++;
    if (screenReflections) {
        slots.screenDepth = next++;
        slots.previousDepth = next++;
        slots.previousColour = next++;
    }
    slots.firstSkyLayerLight = next;
    slots.count = next + static_cast<std::uint32_t>(skyLayerLights);
    return slots;
}

/// SS 4.10: fixed, with no adaptation. Measured, not chosen: 5.03 is the
/// exposure whose displayed frames best match the original game's over the
/// PlayerStart views of DM-Deck16][, AS-Frigate and DM-Fetid, drawn from the
/// same cameras and tone mapped per pixel: pooled block RMS 32.01 (UTA-0192,
/// ut-ants-uta0192/crosscheck2.py). It was fitted jointly with a zone ambient
/// scale of 0.75; UTA-0292 later withdrew zone ambient and did not refit it.
/// Refit it whenever a change moves what a unit of light is worth: score those
/// views against the original's at each candidate exposure and keep the
/// joint best of the pair shipped; the method and scripts are on UTA-0156.
/// Superseded fits: docs/exposure-fits-history.md.
/// GRADED, from UTA-0192, by tests/device/RenderOutputStageTest.cpp: every
/// other device test sets linearOutput and reads back before the post chain, so
/// until then nothing in the tier graded this constant at all.
constexpr float EXPOSURE = 5.03f;
// UTA-0383: the bake stores a painted sky dimmed by this, so the two move together.
static_assert(EXPOSURE == ubundle::PAINTED_SKY_EXPOSURE);

/// UTA-0053's emissive bloom, as LearnOpenGL's physically based bloom builds it
/// (learnopengl.com/Guest-Articles/2022/Phys.-Based-Bloom, after Jimenez's
/// SIGGRAPH 2014 Call of Duty: Advanced Warfare talk): five levels, each half
/// the one before, an upsample radius of 0.005, and 0.04 of the result. Only
/// emission feeds it, so the frame adds it rather than mixing it in.
constexpr std::size_t BLOOM_LEVELS = 5;
constexpr float BLOOM_RADIUS = 0.005f;
constexpr float BLOOM_STRENGTH = 0.04f;

/// UTA-0053: the look every map without its own grade shares -- a tenth more
/// contrast and saturation, and no warmth. That maps share one look is the
/// user's decision (2026-11-28); these values are UTA-0053's pick, gentle on
/// purpose because they apply to maps nobody has looked at under them.
constexpr ubundle::Grade SHARED_GRADE{.contrast = 1.1f, .saturation = 1.1f, .warmth = 0.0f};

/// UTA-0053: how many texels past the drawn region FSR 1's EASU reads. Its
/// twelve taps reach two past the texel under the output pixel
/// (third_party/fsr1/ffx_fsr1.h, FsrEasuF), and that texel is at most the
/// region's last.
constexpr std::uint32_t EASU_REACH = 2;

/// UTA-0263 SS 4.4: the flame clock's period in seconds. At 4096 a float still
/// resolves half a millisecond; a flame jumps once at each wrap, every 68 min.
constexpr double FLAME_CLOCK_WRAP = 4096.0;
/// UTA-0019 SS 4.8: a stand-in line is never drawn thinner than two of the
/// region's pixels, so a far beam stays seen.
constexpr float LINE_MINIMUM_HALF_PIXELS = 1.0f;
// UTA-0337: how fast a painted sky's clouds drift, in their plane's units a
// second -- the plane at height 2/3, so 0.0075 is clouds 2 km up moving
// 10 m/s: a cloud crosses its own width in about two minutes. Not wrapped:
// the noise does not repeat, so a wrap would jump. A float still moves it
// smoothly after a day on the light clock (about 650 units, a step of 6e-5
// against 1.2e-4 a frame at 60 fps).
constexpr std::array<double, 2> PAINTED_SKY_WIND{0.0072, 0.0021};
/// UTA-0215: how many specks drift in the water about the eye, which
/// mote.vert places from their index alone.
constexpr std::uint32_t MOTE_COUNT = 800;

/// What identifies an uploaded bundle: the object, the size of every section
/// this renderer uploads, and a hash of a bounded sample of their bytes.
/// shapeOf mirrors by hand what the uploaders read: Renderer::Impl::upload,
/// uploadShadowMask, MaterialSet::upload and SceneGeometry::upload, which
/// each point back here. A field read there and not sampled here keeps the
/// old upload when only it changes.
///
/// THE SAMPLE IS WHAT CATCHES A RELOAD. A caller that loads another map of the
/// same sizes into the same storage -- a std::optional re-emplaced, say --
/// hands draw the same address, and the address and sizes alone would keep
/// drawing the old map's upload. The sample covers every material id, every
/// texture's name, format and first and last block, and the first and last
/// vertex and index of each geometry, so it stays cheap per frame.
///
/// releaseTextureBytes (UTA-0654) empties every texture's blocks and takes
/// the shape again, so a released bundle matches and is not uploaded.
///
/// What it cannot see: an edit in place that changes only unsampled bytes. The
/// movers' transforms are read every frame and need no upload. The lights are
/// read every frame too, but upload sizes the light and shadow-face buffers by
/// how many draw directly and finds each one's zone from where it stands, so
/// both are sampled for every light (review-code 2026-10-15).
/// ZONE is sampled whole: it holds at most ZONE_LIMIT entries (UTA-0156).
/// AOCC by its size and the ends of its uvs and texels (UTA-0164).
/// SMSK by its sizes and the ends of its arrays (UTA-0326).
/// ROOM by each room's zone, its zone-to-room table whole, and the ends of its
/// nodes and leaf zones: upload finds each light's zone and the sky layers'
/// zone in it (UTA-0399).
struct BundleShape {
    const ubundle::Bundle* address = nullptr;
    std::size_t vertices = 0, indices = 0, batches = 0, textures = 0, materials = 0, movers = 0, moverIndices = 0,
                lights = 0, probes = 0, zones = 0, flames = 0, grass = 0;
    bool occlusion = false;
    bool shadowMask = false;
    bool skyView = false;
    std::uint64_t sample = 0;
    bool operator==(const BundleShape&) const = default;
};

/// FNV-1a, 64-bit, folded over whatever it is given.
class Fnv {
public:
    void add(std::span<const std::byte> bytes) noexcept {
        for (const std::byte b : bytes) hash_ = (hash_ ^ std::to_integer<std::uint64_t>(b)) * 0x100000001b3ULL;
    }
    template <class T>
    void addValue(const T& value) noexcept { add(std::as_bytes(std::span(&value, 1))); }
    template <class T>
    void addEnds(std::span<const T> values) noexcept {
        addValue(values.size());
        if (values.empty()) return;
        add(std::as_bytes(values.first(1)));
        add(std::as_bytes(values.last(1)));
    }
    [[nodiscard]] std::uint64_t value() const noexcept { return hash_; }

private:
    std::uint64_t hash_ = 0xcbf29ce484222325ULL;
};

void sampleGeometry(Fnv& fnv, const ubundle::Geometry& geometry) {
    fnv.addEnds(std::span<const ubundle::GeometryVertex>(geometry.vertices));
    fnv.addEnds(std::span<const std::uint32_t>(geometry.indices));
    for (const ubundle::GeometryBatch& batch : geometry.batches) {
        fnv.add(std::as_bytes(std::span(batch.material)));
        fnv.addValue(batch.polyFlags);
        fnv.addValue(batch.firstIndex);
        fnv.addValue(batch.indexCount);
        fnv.addValue(batch.panRate); // UTA-0269, uploaded with the draws
    }
}

BundleShape shapeOf(const ubundle::Bundle& bundle) {
    BundleShape shape;
    shape.address = &bundle;
    Fnv fnv;
    if (bundle.geometry) sampleGeometry(fnv, *bundle.geometry);
    if (bundle.movers)
        for (const ubundle::MoverShape& mover : *bundle.movers) {
            sampleGeometry(fnv, mover.geometry);
            fnv.addValue(mover.still); // UTA-0439 SS 4.4: it decides which vertices read AOCC and SMSK
        }
    if (bundle.materials) {
        for (const ubundle::MaterialRecord& record : *bundle.materials) {
            fnv.add(std::as_bytes(std::span(record.id)));
            fnv.addValue(record.metallic);
            fnv.addValue(record.parallaxDepth); // uploaded, so a change must re-upload
            fnv.addValue(record.tileKind);      // UTA-0277 SS 4.1, uploaded too
            fnv.addValue(record.pane);          // UTA-0272, uploaded too
            fnv.addValue(record.acid ? (*record.acid ? 2 : 1) : 0); // UTA-0686, uploaded too
            if (record.flame) fnv.addValue(record.flame->ramp); // UTA-0263 SS 4.2, uploaded too
            if (record.liquid) { // UTA-0105 SS 4.2, uploaded too
                const ubundle::LiquidLook& look = *record.liquid;
                fnv.addValue(static_cast<std::uint8_t>(look.kind));
                fnv.addValue(look.amplitude);
                fnv.addValue(look.frequency);
                fnv.addValue(look.panning);
                fnv.addValue(look.moveIce); // UTA-0270
                fnv.addValue(look.pan);
                fnv.addValue(look.bump);
                fnv.addValue(look.size);
                fnv.addValue(look.ramp);
            }
            if (record.fire) { // UTA-0286 SS 4.2, uploaded too
                const ubundle::FireLook& look = *record.fire;
                fnv.addValue(look.size);
                fnv.addValue(look.renderHeat);
                fnv.addValue(look.rising);
                fnv.addValue(look.masked);
                fnv.addValue(look.sparksLimit);
                fnv.addValue(look.maxFrameRate);
                fnv.addValue(look.palette);
                fnv.add(std::as_bytes(std::span(look.sparks)));
            }
        }
    }
    // UTA-0156 SS 4.4: a bundle differing only in its zones must re-upload them.
    if (bundle.zones) {
        shape.zones = bundle.zones->size();
        for (const ubundle::Zone& zone : *bundle.zones) {
            fnv.addValue(zone.brightness);
            fnv.addValue(zone.hue);
            fnv.addValue(zone.saturation);
            fnv.addValue(zone.fog); // UTA-0015
            fnv.addValue(zone.panSpeed); // UTA-0276
            fnv.addValue(zone.water);    // UTA-0215: the caustics read it
            fnv.addValue(zone.pain);     // UTA-0280: with the damage, where a liquid reacts
            fnv.addValue(zone.damagePerSec);
        }
    }
    if (bundle.textures) {
        for (const ubundle::CompressedTexture& texture : *bundle.textures) {
            fnv.add(std::as_bytes(std::span(texture.name)));
            fnv.addValue(texture.format);
            fnv.addValue(texture.width);
            fnv.addValue(texture.height);
            fnv.addValue(texture.mipCount);
            const std::span<const std::byte> blocks(texture.blocks);
            const std::size_t block = std::min<std::size_t>(16, blocks.size());
            fnv.add(blocks.first(block));
            fnv.add(blocks.last(block));
        }
    }
    if (bundle.lightProbes) {
        fnv.addValue(bundle.lightProbes->spacing);
        fnv.addEnds(std::span<const ubundle::LightProbe>(bundle.lightProbes->probes));
        fnv.addEnds(std::span<const float>(bundle.lightProbes->sunSeen)); // UTA-0338, uploaded with the probes
        fnv.addEnds(std::span<const float>(bundle.lightProbes->skySeen)); // UTA-0387, the same
        fnv.addEnds(std::span<const std::array<float, 6>>(bundle.lightProbes->reach)); // UTA-0397, the same
    }
    // UTA-0164 SS 4.5: a bundle differing only in its occlusion must re-upload it.
    if (bundle.occlusion) {
        shape.occlusion = true;
        fnv.addValue(bundle.occlusion->texelSize);
        fnv.addValue(bundle.occlusion->width);
        fnv.addValue(bundle.occlusion->height);
        fnv.addEnds(std::span<const std::array<float, 2>>(bundle.occlusion->uv));
        fnv.addEnds(std::span<const std::uint8_t>(bundle.occlusion->texels));
    }
    // UTA-0326 SS 4.5: and one differing only in its shadow mask.
    if (bundle.shadowMask) {
        const ubundle::ShadowMask& mask = *bundle.shadowMask;
        shape.shadowMask = true;
        fnv.addValue(mask.texelSize);
        fnv.addValue(mask.width);
        fnv.addValue(mask.height);
        fnv.addEnds(std::span<const std::uint32_t>(mask.vertexChart));
        fnv.addEnds(std::span<const std::array<float, 2>>(mask.vertexTexel));
        fnv.addEnds(std::span<const ubundle::MaskChart>(mask.charts));
        fnv.addEnds(std::span<const ubundle::MaskPair>(mask.pairs));
        fnv.addEnds(std::span<const std::uint8_t>(mask.texels));
    }
    // UTA-0263 SS 4.3: a bundle differing only in its flames must re-upload them.
    if (bundle.flames) {
        shape.flames = bundle.flames->size();
        fnv.addEnds(std::span<const ubundle::Flame>(*bundle.flames));
    }
    // UTA-0293 SS 4.3: a bundle differing only in its grass must re-upload it.
    if (bundle.grass) {
        shape.grass = bundle.grass->clumps.size();
        fnv.addEnds(std::span<const ubundle::GrassClump>(bundle.grass->clumps));
        fnv.addEnds(std::span<const ubundle::GrassCell>(bundle.grass->cells));
    }
    // UTA-0350 SS 4.4: upload() reads the sky view, and whether there is one
    // decides between it and the painted sky.
    if (const std::optional<ubundle::SkyView> view = ubundle::skyViewOf(bundle)) {
        shape.skyView = true;
        fnv.addValue(view->location);
    }
    // UTA-0399: upload() finds each light's zone, and the sky layers', in the rooms.
    if (bundle.rooms) {
        const umap::RoomMap& rooms = *bundle.rooms;
        fnv.addValue(rooms.rooms.size());
        for (const umap::Room& room : rooms.rooms) fnv.addValue(room.zoneIndex);
        fnv.addValue(rooms.roomForZone.size());
        fnv.add(std::as_bytes(std::span(rooms.roomForZone)));
        // Field by field: a Node has padding, which a byte hash would read.
        fnv.addValue(rooms.nodes.size());
        if (!rooms.nodes.empty())
            for (const umap::RoomMap::Node* node : {&rooms.nodes.front(), &rooms.nodes.back()}) {
                fnv.addValue(node->normal);
                fnv.addValue(node->w);
                fnv.addValue(node->iFront);
                fnv.addValue(node->iBack);
                fnv.addValue(node->iLeaf);
                fnv.addValue(node->iZone);
            }
        fnv.addEnds(std::span<const std::uint8_t>(rooms.leafZone));
    }
    if (bundle.lights)
        for (const ubundle::Light& light : *bundle.lights) {
            fnv.addValue(drawsDirectly(light));
            fnv.addValue(light.location);
            fnv.addValue(light.stripFrom);
        }
    shape.sample = fnv.value();
    if (bundle.geometry) {
        shape.vertices = bundle.geometry->vertices.size();
        shape.indices = bundle.geometry->indices.size();
        shape.batches = bundle.geometry->batches.size();
    }
    if (bundle.textures) shape.textures = bundle.textures->size();
    if (bundle.materials) shape.materials = bundle.materials->size();
    if (bundle.lights) shape.lights = bundle.lights->size();
    if (bundle.lightProbes) shape.probes = bundle.lightProbes->probes.size();
    if (bundle.movers) {
        shape.movers = bundle.movers->size();
        for (const ubundle::MoverShape& mover : *bundle.movers) shape.moverIndices += mover.geometry.indices.size();
    }
    return shape;
}

/// IEEE 754 binary16 to float.
float halfToFloat(std::uint16_t half) noexcept {
    const std::uint32_t sign = (half >> 15) & 1u;
    const std::uint32_t exponent = (half >> 10) & 0x1Fu;
    const std::uint32_t mantissa = half & 0x3FFu;
    float magnitude;
    if (exponent == 0) {
        magnitude = std::ldexp(static_cast<float>(mantissa), -24);
    } else if (exponent == 31) {
        magnitude = mantissa == 0 ? std::numeric_limits<float>::infinity() : std::numeric_limits<float>::quiet_NaN();
    } else {
        magnitude = std::ldexp(static_cast<float>(mantissa + 1024u), static_cast<int>(exponent) - 25);
    }
    return sign != 0 ? -magnitude : magnitude;
}

/// Whether `model` turns space inside out: its upper 3x3 has a negative
/// determinant, which a negative postScale on one axis gives. Such a model
/// reverses the screen winding of every triangle it places.
bool mirrors(const gpu::Mat4& m) noexcept {
    const double det = m[0] * (static_cast<double>(m[5]) * m[10] - static_cast<double>(m[9]) * m[6])
                       - m[4] * (static_cast<double>(m[1]) * m[10] - static_cast<double>(m[9]) * m[2])
                       + m[8] * (static_cast<double>(m[1]) * m[6] - static_cast<double>(m[5]) * m[2]);
    return det < 0;
}

using Box = Bounds;

/// SS 4.11 provision 3: where a UI pass draws, at output resolution, into the
/// presented image rather than into anything an upscaler would consume. uui
/// does not exist yet, so the pass is empty; its position is the provision.
void compositeUi(VkCommandBuffer /*commands*/) {}

/// A global memory dependency: `srcAccess` at `srcStage` made visible to
/// `dstAccess` at `dstStage`. An image transition orders only its own image,
/// so a buffer or a GENERAL image written by one pass and read by the next
/// needs this (review, 2026-09-26).
void memoryBarrier(VkCommandBuffer commands, VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                   VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
    VkMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
    barrier.srcStageMask = srcStage;
    barrier.srcAccessMask = srcAccess;
    barrier.dstStageMask = dstStage;
    barrier.dstAccessMask = dstAccess;
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &dependency);
}

void copySceneTarget(VkCommandBuffer commands, Image& source, Image& target, VkExtent2D region) {
    VkImageCopy copy{};
    copy.srcSubresource = {aspectOf(source.desc().format), 0, 0, 1};
    copy.dstSubresource = copy.srcSubresource;
    copy.extent = {region.width, region.height, 1};
    source.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    target.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vkCmdCopyImage(commands, source.handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target.handle(),
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
}

/// UTA-0301, UTA-0045: each level halves the last, a box filter for the reflected lobe.
void blurMips(VkCommandBuffer commands, Image& image) {
    const ImageDesc& desc = image.desc();
    const std::uint32_t layers = desc.cubes == 0 ? 1 : 6 * desc.cubes;
    VkOffset3D size{static_cast<std::int32_t>(desc.width), static_cast<std::int32_t>(desc.height), 1};
    image.transition(commands, VK_IMAGE_LAYOUT_GENERAL);
    for (std::uint32_t level = 1; level < desc.mipLevels; ++level) {
        VkImageBlit blit{};
        blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level - 1, 0, layers};
        blit.srcOffsets[1] = size;
        size = {std::max(1, size.x / 2), std::max(1, size.y / 2), 1};
        blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, layers};
        blit.dstOffsets[1] = size;
        vkCmdBlitImage(commands, image.handle(), VK_IMAGE_LAYOUT_GENERAL, image.handle(),
                       VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_LINEAR);
        memoryBarrier(commands, VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    }
    image.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

/// The viewport and scissor over `extent` from the top-left corner.
void setViewportTo(VkCommandBuffer commands, VkExtent2D extent) {
    const VkViewport viewport{0, 0, static_cast<float>(extent.width), static_cast<float>(extent.height), 0, 1};
    const VkRect2D scissor{{0, 0}, extent};
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &scissor);
}

/// Which of the scene's passes recordBatches draws for. UTA-0273: Refract is
/// the translucent pass's second half, the refracting water alone.
/// CutoutEdge (UTA-0054) is the edges of masked surfaces' holes, before the rest of it.
enum class ScenePass : std::uint8_t { Depth, Opaque, CutoutEdge, Translucent, Refract };

/// The scene's targets -- colour, velocity, emission and depth -- over the
/// drawn region. Each pass after the first loads what the one before stored.
struct SceneTargets {
    std::array<VkRenderingAttachmentInfo, 3> colours{};
    VkRenderingAttachmentInfo depth{};
    VkRect2D area{};

    /// Rendering into the first `colourCount` colours and the depth. Points
    /// into this object, so it is used before this object moves.
    [[nodiscard]] VkRenderingInfo rendering(std::uint32_t colourCount) const {
        VkRenderingInfo info{};
        info.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        info.renderArea = area;
        info.layerCount = 1;
        info.colorAttachmentCount = colourCount;
        info.pColorAttachments = colourCount != 0 ? colours.data() : nullptr;
        info.pDepthAttachment = &depth;
        return info;
    }
};

/// A view's camera transforms: SS 4.3's, and the jittered one it draws with.
struct ViewMatrices {
    gpu::Mat4 view;
    gpu::Mat4 viewProj;        ///< unjittered
    gpu::Mat4 drawnProjection; ///< jittered when the tier jitters
};

/// One shadow tile to draw: what sees it, where it is, and -- UTA-0339 -- the one
/// object it shows, or gpu::NONE for all of them.
struct TileDraw {
    gpu::Mat4 viewProj;
    AtlasTile tile;
    std::uint32_t object = gpu::NONE;
};

/// UTA-0015's per-frame fog constants, and how many glowing lights missed the cap.
struct FogSetup {
    gpu::FogConstants constants{};
    std::uint32_t droppedVolumeLights = 0;
};

/// When drawView's steps began and ended, for SS 6's stats.
struct FrameTimes {
    std::chrono::steady_clock::time_point viewStarted; ///< drawView entered
    std::chrono::steady_clock::time_point started;     ///< recording began
    std::chrono::steady_clock::duration recording{};
    /// UTA-0653: beginSlot's wait for the slot's last frame, before drawView
    /// starts, so outside prepare's span.
    std::chrono::steady_clock::duration waiting{};
};

/// UTA-0019 SS 4.8: consecutive shapes one draw takes -- one kind, one pipeline.
struct ShapeRun {
    std::uint32_t kind = 0;
    bool blended = false;
    std::uint32_t first = 0, count = 0;
};

static_assert(std::to_underlying(Shape::Kind::Sphere) == gpu::SHAPE_SPHERE);
static_assert(std::to_underlying(Shape::Kind::Line) == gpu::SHAPE_LINE);
static_assert(std::to_underlying(Shape::Kind::Cylinder) == gpu::SHAPE_CYLINDER);

/// UTA-0019 SS 4.8: `shapes` as shape.vert reads them, into `out` in draw
/// order, and the runs that draw them. Opaque shapes first, by kind; then the
/// blended ones, farthest from `eye` first, so each blends over what lies
/// behind it. A shape with a value that is not finite, an unknown kind or no
/// alpha is left out. `colourScale` undoes the exposure the output stage
/// applies, so a shape shows the colour it was given.
std::vector<ShapeRun> packShapes(std::span<const Shape> shapes, std::array<float, 3> eye, float colourScale,
                                 std::vector<gpu::ShapeInstance>& out) {
    struct Placed {
        gpu::ShapeInstance instance;
        bool blended;
        float distance; ///< squared, from the eye
    };
    const auto finite = [](std::span<const float> values) {
        return std::ranges::all_of(values, [](float v) { return std::isfinite(v); });
    };
    std::vector<Placed> placed;
    placed.reserve(shapes.size());
    for (const Shape& shape : shapes) {
        const std::uint32_t kind = std::to_underlying(shape.kind);
        if (kind >= gpu::SHAPE_VERTICES.size() || !finite(shape.a) || !finite(shape.b) || !finite(shape.colour)
            || !std::isfinite(shape.radius) || !std::isfinite(shape.halfHeight))
            continue;
        const float alpha = std::min(shape.colour[3], 1.0f);
        if (alpha <= 0) continue;
        gpu::ShapeInstance instance{};
        instance.a = shape.a;
        instance.kind = kind;
        instance.b = shape.b;
        instance.radius = shape.radius;
        instance.halfHeight = shape.halfHeight;
        for (std::size_t c = 0; c < 3; ++c) instance.colour[c] = std::max(shape.colour[c], 0.0f) * colourScale;
        instance.colour[3] = alpha;
        float distance = 0;
        for (std::size_t c = 0; c < 3; ++c) {
            const float centre = kind == gpu::SHAPE_LINE ? 0.5f * (shape.a[c] + shape.b[c]) : shape.a[c];
            distance += (centre - eye[c]) * (centre - eye[c]);
        }
        placed.push_back({instance, alpha < 1, distance});
    }
    std::ranges::stable_sort(placed, [](const Placed& x, const Placed& y) {
        if (x.blended != y.blended) return !x.blended;
        return x.blended ? x.distance > y.distance : x.instance.kind < y.instance.kind;
    });
    out.clear();
    std::vector<ShapeRun> runs;
    for (const Placed& p : placed) {
        const auto index = static_cast<std::uint32_t>(out.size());
        out.push_back(p.instance);
        if (!runs.empty() && runs.back().kind == p.instance.kind && runs.back().blended == p.blended)
            ++runs.back().count;
        else
            runs.push_back({p.instance.kind, p.blended, index, 1});
    }
    return runs;
}

/// UTA-0653 SS 4.1: what one frame in flight owns -- its commands, the fence
/// that says it finished, the presenting path's acquire semaphore, every
/// buffer the host writes or reads back each frame, and the two descriptor
/// sets that name them. The host touches none of it while `pending` is set.
struct FrameSlot {
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE;
    VkDescriptorSet sceneSet = VK_NULL_HANDLE, fogSet = VK_NULL_HANDLE;
    Buffer frameData, objects, lights, shadowFaces, clusterBounds, volumeLightIndices;
    /// SS 6's overflow counts, which the GPU writes and the host reads back
    /// once the frame finishes (UTA-0209: host-cached).
    Buffer clusterCounts;
    /// UTA-0300: the frame's scene, METER_WIDTH by METER_HEIGHT half-float
    /// texels, read back as clusterCounts is.
    Buffer meter;
    /// Grown, never shrunk: UTA-0321's coronas, UTA-0019's shapes and UTA-0470's blasts.
    Buffer coronas, shapeInstances, blastInstances;
    /// UTA-0452: overlayPixelsHeld black texels, then as many white.
    Buffer overlayPixels;
    std::uint64_t overlayPixelsHeld = 0;
    /// The frame submitted from here and not yet read back.
    struct Pending {
        std::uint64_t frame = 0;
        bool steers = false; ///< the controller reads its time (UTA-0051 SS 4.4)
        bool metered = false; ///< `meter` holds its scene (UTA-0300)
        bool mirrorView = false; ///< UTA-0299: a mirrored view, whose times the next frame's take in
        std::uint64_t mirrorsAsked = 0; ///< UTA-0299: bit i: DrawItem::mirrorQuery i was asked
        std::chrono::steady_clock::time_point submitted;
    };
    std::optional<Pending> pending;
};

} // namespace

struct Renderer::Impl {
    Config config;

    // Declared first, so destroyed last: everything below is made from it.
    std::unique_ptr<Gpu> gpu;
    std::unique_ptr<Pipelines> pipelines;
    /// SS 4.3's presenting path; null on the surfaceless one. After the Gpu, so
    /// destroyed before it and before its surface.
    std::unique_ptr<Swapchain> swapchain;

    VkSampler materialSampler = VK_NULL_HANDLE;
    VkSampler nearestSampler = VK_NULL_HANDLE;
    VkSampler shadowSampler = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    /// UTA-0653 SS 4.1: one slot a frame in flight; a frame takes slot
    /// frameIndex % framesInFlight, and waits on that slot's fence before it
    /// writes anything the slot owns.
    std::array<FrameSlot, FRAMES_IN_FLIGHT> slots;
    std::uint32_t framesInFlight = FRAMES_IN_FLIGHT;
    std::uint32_t slotIndex = 0;
    [[nodiscard]] FrameSlot& slot() noexcept { return slots[slotIndex]; }
    /// UTA-0653 SS 4.4: the GPU's figures of each frame read since the last
    /// takeFinishedFrames().
    std::vector<FinishedFrame> finishedFrames;
    /// How long the last beginSlot waited, which FrameStats::waitMilliseconds
    /// reports.
    std::chrono::steady_clock::duration slotWait{};
    /// UTA-0653 SS 4.1: take frameIndex's slot, waiting for its last frame.
    Result<void> beginSlot() {
        const auto started = std::chrono::steady_clock::now();
        slotIndex = static_cast<std::uint32_t>(frameIndex % framesInFlight);
        UTA_CHECK(finishSlot(slotIndex));
        slotWait = std::chrono::steady_clock::now() - started;
        return {};
    }
    VkDescriptorSet postSet = VK_NULL_HANDLE;
    /// UTA-0154: EASU's set reads the upscale input, or FXAA's copy of it
    /// where the frame is anti-aliased; RCAS's reads EASU's output.
    VkDescriptorSet easuSet = VK_NULL_HANDLE, rcasSet = VK_NULL_HANDLE;
    /// UTA-0053: FXAA's set reads the upscale input.
    VkDescriptorSet fxaaSet = VK_NULL_HANDLE;
    /// UTA-0053: the bloom chain's source sets -- the emission target's, then
    /// each level's.
    VkDescriptorSet emissionSet = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, BLOOM_LEVELS> bloomSets{};
    VkSampler bloomSampler = VK_NULL_HANDLE;
    /// UTA-0273 SS 4.3: the refracting water's scene copy and depth; written
    /// only where the tier refracts.
    VkDescriptorSet refractSet = VK_NULL_HANDLE;

    Image hdr, velocity, depth, output;
    /// UTA-0273 SS 4.2: hdr as it stood before the refracting water drew. Made
    /// only where the tier refracts.
    Image sceneCopy;
    /// UTA-0045: the pre-pass plus opaque shapes, and the previous player view's depth and HDR.
    /// UTA-0653 SS 4.2 orders these across frames, as it does the fog history.
    Image screenDepth, previousDepth, previousColour;
    VkSampler historySampler = VK_NULL_HANDLE;
    std::optional<std::array<float, 4>> previousProjection;
    [[nodiscard]] bool roomReflectionsEnabled() const noexcept {
        return config.roomReflections && config.specular && !config.lightTerms && enabled(Feature::RoomReflections, tier);
    }
    [[nodiscard]] bool keepsReflections() const noexcept {
        return previousColour.view() != VK_NULL_HANDLE && !skyCapturing && !roomCapturing && !mirrorView;
    }
    /// UTA-0154: FSR 1's input and EASU's output. Only a renderer whose scale
    /// can drop below 1 makes them, but an anti-aliased one makes the input
    /// too, for FXAA to read (UTA-0053).
    Image upscaleInput, upscaled;
    /// UTA-0053: FXAA's copy of the upscale input, for EASU; made where both are.
    Image antialiased;
    /// UTA-0054: contact.frag's, at half the output's size, from Medium up.
    Image contact;
    /// Whether this view draws `contact`. The sky holds nothing it would
    /// show on, and a mirrored view is small.
    [[nodiscard]] bool drawsContact() const noexcept {
        return contact.view() != VK_NULL_HANDLE && !skyCapturing && !mirrorView;
    }
    Image shadowAtlas;
    /// UTA-0053: the forward pass's emission, and the bloom chain built from it.
    Image emission;
    std::array<Image, BLOOM_LEVELS> bloom;
    /// UTA-0300: hdr shrunk, each slot's `meter` copied from it; the eye that
    /// follows it; and when the last frame it saw was submitted.
    Image meterImage;
    EyeAdaptation eye;
    std::optional<std::chrono::steady_clock::time_point> eyeSaw;
    std::uint64_t eyeFrom = 0; ///< the first frame index the eye may adapt to
    /// Whether this frame's exposure follows the eye, and so is metered.
    [[nodiscard]] bool adapts() const noexcept {
        return config.eyeAdaptation && enabled(Feature::EyeAdaptation, tier) && !config.linearOutput &&
               !config.lightTerms && !pinnedLightSeconds && !skyCapturing && !roomCapturing;
    }
    void forgetScene() noexcept {
        eye.reset();
        eyeSaw.reset();
        eyeFrom = frameIndex; // a frame still on the GPU saw the old view
    }

    Buffer clusterIndices;
    Buffer probeCells, probes;
    std::uint32_t probeSpacing = 0, probeCount = 0, probeTableMask = 0, probeLongestRun = 0;
    /// What upload sized each slot's `lights` and `shadowFaces` for, in records; draw
    /// refuses a frame that would write past either (review-code 2026-10-15).
    std::size_t lightCapacity = 0, shadowFaceCapacity = 0;
    Buffer zones; ///< UTA-0156 SS 4.4
    /// UTA-0263 SS 4.4: the camera-facing flames, one zero record when there
    /// are none so the binding is never empty, and how many to draw.
    Buffer flames;
    std::uint32_t flameCount = 0;
    /// UTA-0280: where the level's harmful liquids react, by cell, null below
    /// Medium or where none does; and the cells this view sees.
    Buffer reactionPoints;
    std::vector<ReactionCell> reactionCells;
    std::vector<std::uint32_t> reactionDraws;
    /// UTA-0321: how many of this frame's coronas (FrameSlot::coronas) to
    /// draw: none at a tier without them or in a face of the sky.
    std::uint32_t coronaCount = 0;
    /// UTA-0470: the blasts setBlasts holds, and how many this frame draws.
    std::vector<Blast> blasts;
    std::uint32_t blastCount = 0;
    /// UTA-0293 SS 4.4: the clumps, one zero record below High or when there
    /// are none so the binding is never empty; their cells; and the draws
    /// this view's culling kept.
    Buffer grass;
    std::vector<GrassRun> grassRuns;
    std::vector<GrassDraw> grassDraws;
    /// UTA-0448: the part of the frame the refracting water can read, which
    /// alone is copied; empty where no such water is on the frame.
    PixelRect refractionCopy;
    /// UTA-0015 SS 4.3 and SS 4.4: the fog volume's images, one texel each below
    /// its tier; the volumetric lights a frame glows; the fog stages' set; and
    /// each drawn light's zone, found once per upload. UTA-0333: the haze's
    /// copy of the shadow atlas, one texel below the fog's tier. UTA-0356: the
    /// last frame's scattering, and how many frames it holds since a cut.
    Image fogScattering, fogIntegrated, hazeShadow, fogHistory;
    std::uint64_t fogFrames = 0;
    std::vector<std::uint8_t> lightZones;
    ShadowPlanner shadowPlanner;
    /// UTA-0339: the movers' shadows in sunlight, and their tiles -- one texel
    /// where the level has none to draw or the tier draws none.
    SunShadowPlanner sunShadowPlanner;
    Image sunShadowAtlas;
    /// UTA-0301: the pictures shiny surfaces show, as cube maps -- one texel
    /// where the level has none -- and where each was taken. Drawn before the
    /// level's first frame, while `roomsPending`; read once `roomsReady`.
    Image roomPictures;
    std::vector<RoomView> roomViews;
    bool roomsPending = false, roomsReady = false, roomCapturing = false;
    /// UTA-0322: per directLights light, whether a surface reads its tiles up
    /// close -- one of its SMSK pairs is moverReach. Empty with no SMSK, which
    /// marks every light near.
    std::vector<bool> nearLights;
    /// UTA-0163: where the level's sky is drawn from, its six faces three
    /// across and two down, whether a draw has still to fill them, and whether
    /// they are filled. The scene set array's texture after the materials.
    std::optional<SkyView> skyView;
    Image sky;
    /// UTA-0164 SS 4.5: the level's occlusion atlas, empty when the bundle has
    /// no AOCC or the tier draws none. The array's texture after the sky's.
    Image occlusion;
    /// UTA-0326 SS 4.5: the level's shadow mask atlas, empty when the bundle
    /// has no SMSK; the array's texture after the occlusion atlas. Its charts
    /// and pairs hold one zero record each with no SMSK, so neither is empty.
    Image shadowMask;
    Buffer maskCharts;
    Buffer maskPairs;
    bool skyPending = false;
    bool skyReady = false;
    /// UTA-0337: the sky zone's panned sheets, and each one's light, captured
    /// as the sky's faces are; the array's last textures, after the mask. While
    /// the faces are captured, skyCapturing is set and skyLayerCapture says
    /// which: 0 the sky without its layers, k + 1 layer k's light alone.
    SkyLayers skyLayers;
    /// UTA-0337 part 3: outdoorExtent of the level, the outdoor haze's scale.
    float outdoorExtent = 0;
    std::optional<OpenSea> openSea; ///< UTA-0330: the level's, found once
    std::vector<Image> skyLayerLights;
    bool skyCapturing = false;
    std::uint32_t skyLayerCapture = 0;
    /// UTA-0299: the mirrored view, drawn before the frame that shows it. One
    /// mirror a frame; any other draws as the plain translucent surface it is.
    /// The image is made only for a level with a mirror.
    Image mirrorImage;
    bool mirrorView = false;                  ///< set while the mirrored view is drawn
    std::optional<std::uint32_t> mirrorShown; ///< whose view mirrorImage holds for this frame
    VkExtent2D mirrorRegion{};                ///< the part of mirrorImage drawn
    /// Whether each mirror was seen past the walls when last asked: an
    /// occlusion query a batch of it, a range a slot. All seen after a cut.
    VkQueryPool mirrorQueries = VK_NULL_HANDLE;
    std::vector<bool> mirrorSeen;
    std::uint64_t mirrorsAsked = 0; ///< the frame being recorded's Pending::mirrorsAsked
    std::uint64_t mirrorCut = 0;    ///< the first frame index since the last cut
    std::optional<Camera> mirrorCamera; ///< the last frame's, to tell a cut
    double mirrorMilliseconds = 0;  ///< the mirrored view's time, for the frame it is part of
    std::array<double, GPU_PASS_COUNT> mirrorPassMilliseconds{};
    FrameTimes mirrorTimes;         ///< the same view's host times,
    std::uint32_t mirrorTiles = 0;  ///< and the shadow tiles it drew
    /// Each mover's box in its own pivot space, for SS 4.8's redraw test.
    std::vector<Box> moverBounds;

    BundleShape shape;
    std::optional<MaterialSet> materials;
    std::optional<SceneGeometry> geometry;

    std::optional<gpu::Mat4> previousViewProj;
    std::optional<float> previousFlameSeconds; // UTA-0055 SS 4.5, cleared with previousViewProj
    std::vector<gpu::Mat4> previousModels;
    /// Each object's model when the shadows were last planned. Not
    /// previousModels: UTA-0299's mirrored view plans them within a frame.
    std::vector<gpu::Mat4> plannedModels;
    /// Per object, whether its model reverses winding -- SS 4.5's mirrored mover.
    std::vector<bool> mirrored;
    bool jitter = false;
    /// A `resize` the next draw has still to apply.
    bool resized = false;
    std::uint64_t frameIndex = 0;
    /// SS 4.9's clock: a flickering light's phase is measured from here.
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    /// UTA-0352: how long the last draw's bundle check took, upload included;
    /// FrameStats::prepareMilliseconds counts it.
    std::chrono::steady_clock::duration bundleCheck{};
    /// Set: every frame draws at this light time instead of reading the clock
    /// (Renderer::pinLightSeconds). UTA-0191 draws one view twice and needs the
    /// two to agree on a pulsing light's phase.
    std::optional<double> pinnedLightSeconds;
    std::optional<double> pinnedRenderScale; // UTA-0372
    /// UTA-0452: the text drawn over each presented frame, and the black and
    /// white texels its copies read (Swapchain::recordBlit). Grown, never shrunk.
    std::string overlayText;
    bool crosshair = false; ///< UTA-0019 SS 4.8, drawn with the overlay
    double crosshairUp = 0; ///< UTA-0021 SS 4.5: of the half-height above the centre
    std::vector<OverlayLabel> overlayLabels; ///< UTA-0020 SS 4.6, drawn with the overlay
    /// UTA-0019 SS 4.8: the stand-in shapes setShapes holds; the draws that
    /// take this frame's records of them (FrameSlot::shapeInstances), empty
    /// when the frame draws none; and what shape.vert is pushed.
    std::vector<Shape> shapes;
    std::vector<ShapeRun> shapeRuns;
    gpu::ShapeConstants shapeConstants{};
    /// The light time the last frame was drawn at, which UTA-0191's capture
    /// records. Kept rather than recomputed: reading the clock again would
    /// return a later time than the frame actually used.
    double lastLightSeconds = 0;
    /// UTA-0276: the camera's zone's pan speeds, u and v, which scale every
    /// panning batch this frame -- the original pans by the viewer's zone.
    std::array<float, 2> cameraPanSpeed{1, 1};
    /// UTA-0215: the camera's zone, whose water flag and tint the output stage applies.
    ubundle::Zone viewZone{};
    bool drawn = false;
    /// The last draw() drew nothing -- minimised, out of date, or failed -- so
    /// the targets hold an older frame (UTA-0228 L5).
    bool lastDrawSkipped = false;
    /// A failed Swapchain::create retired the current handle (UTA-0228 L2).
    bool swapchainRetired = false;
    FrameStats stats;
    /// UTA-0051 SS 4.3: chosen once, at create.
    Tier tier = Tier::Low;
    /// UTA-0053: FXAA's images are made for this renderer's frames. Fixed at
    /// create, from the tier; off where the renderer is made with linearOutput,
    /// whose texels are compared exactly (INV-10), or lightTerms, whose output
    /// is data rather than a picture. A frame drawn after setLinearOutput(true)
    /// skips FXAA too (recordOutput).
    bool antiAliasing = false;
    /// UTA-0053: the grade the output pass applies -- the bundle's, else
    /// SHARED_GRADE -- as PostConstants::grade; zero where the tier has no
    /// ColourGrading, and under linearOutput or lightTerms as FXAA is. Set by
    /// each drawView.
    std::array<float, 4> grade{};
    /// UTA-0051 SS 4.4: the scale dynamic resolution draws the next frame at,
    /// the scale the last frame was drawn at, and the averaged frame time the
    /// controller reads -- which is where its smoothing lives (INV-5).
    double renderScale = 1;
    double drawnScale = 1;
    double averagedMilliseconds = 0;
    /// UTA-0351: GPU_PASS_COUNT + 1 timestamps a frame, the steps' bounds,
    /// for each slot in turn (UTA-0653); null on a queue that keeps none, or
    /// with Config::ignoreTimestamps. A tick's length, and the bits it keeps.
    VkQueryPool passTimes = VK_NULL_HANDLE;
    double timestampNanoseconds = 0;
    std::uint64_t timestampMask = 0;

    ~Impl() {
        if (!gpu) return;
        const VkDevice device = gpu->device();
        vkDeviceWaitIdle(device);
        for (FrameSlot& frameSlot : slots) {
            if (frameSlot.fence != VK_NULL_HANDLE) vkDestroyFence(device, frameSlot.fence, nullptr);
            if (frameSlot.acquired != VK_NULL_HANDLE) vkDestroySemaphore(device, frameSlot.acquired, nullptr);
            if (frameSlot.commands != VK_NULL_HANDLE)
                vkFreeCommandBuffers(device, gpu->commandPool(), 1, &frameSlot.commands);
        }
        if (pool != VK_NULL_HANDLE) vkDestroyDescriptorPool(device, pool, nullptr);
        if (passTimes != VK_NULL_HANDLE) vkDestroyQueryPool(device, passTimes, nullptr);
        if (mirrorQueries != VK_NULL_HANDLE) vkDestroyQueryPool(device, mirrorQueries, nullptr);
        for (VkSampler sampler : {materialSampler, nearestSampler, shadowSampler, bloomSampler, historySampler})
            if (sampler != VK_NULL_HANDLE) vkDestroySampler(device, sampler, nullptr);
    }

    Result<void> createTargets();
    Result<void> createShadowAtlas();
    /// UTA-0339: sunShadowAtlas, for the level sunShadowPlanner was reset for.
    Result<void> createSunShadowAtlas();
    /// UTA-0301: chooses `bundle`'s rooms, marks `table`'s probes with theirs,
    /// and makes the image their pictures go in.
    Result<void> createRoomPictures(const ubundle::Bundle& bundle, ProbeTable& table);
    /// UTA-0301: draws every room's picture.
    Result<void> captureRooms(const ubundle::Bundle& bundle);
    /// A depth image for shadow tiles, cleared to the far plane.
    [[nodiscard]] Result<Image> depthAtlas(std::uint32_t width, std::uint32_t height);

    /// SS 4.3: the targets follow the swapchain's extent, which the surface may
    /// decide. True when that changed the target size.
    bool adoptSwapchainExtent() {
        if (!swapchain || swapchain->empty()) return false;
        const VkExtent2D extent = swapchain->extent();
        if (extent.width == config.width && extent.height == config.height) return false;
        config.width = extent.width;
        config.height = extent.height;
        return true;
    }
    Result<void> createSamplers();
    Result<void> createPassTimes();
    /// UTA-0653: the first of this slot's GPU_PASS_COUNT + 1 timestamps.
    [[nodiscard]] std::uint32_t firstPassTime() const noexcept {
        return slotIndex * static_cast<std::uint32_t>(GPU_PASS_COUNT + 1);
    }
    /// UTA-0653 SS 4.1: the slots' commands, fences and acquire semaphores.
    Result<void> createSlots();
    /// A fresh acquire semaphore for the current slot, whose old one a frame
    /// that failed after acquiring its image leaves signalled.
    Result<void> renewAcquired();
    /// UTA-0653 SS 4.1: wait for slot `index`'s frame, if one is pending, and
    /// read its figures (SS 4.4). Its time steers the controller where the
    /// frame was marked so.
    Result<void> finishSlot(std::uint32_t index);
    /// UTA-0653 SS 4.4: finishSlot for every slot, oldest frame first.
    Result<void> finishAll();
    /// UTA-0299: mirrorImage at the output's size times the tier's share, where
    /// the level has a mirror.
    Result<void> createMirrorImage();
    /// UTA-0299: the mirror this frame shows, if any is in view.
    [[nodiscard]] std::optional<std::uint32_t> chooseMirror(const Camera& camera);
    Result<void> createStandIns();
    Result<void> createFogVolumes();
    Result<void> upload(const ubundle::Bundle& bundle);
    Result<void> uploadAtlas(Image& image, std::uint32_t width, std::uint32_t height,
                             std::span<const std::uint8_t> texels);
    Result<void> uploadShadowMask(const ubundle::Bundle& bundle);
    Result<void> writeDescriptors();
    /// The texture slots of what upload made, by which images exist.
    [[nodiscard]] TextureSlots textureSlots() const {
        return textureSlotsOf(materials->textures().size(), sky.view() != VK_NULL_HANDLE,
                              occlusion.view() != VK_NULL_HANDLE, shadowMask.view() != VK_NULL_HANDLE,
                              mirrorImage.view() != VK_NULL_HANDLE, contact.view() != VK_NULL_HANDLE,
                              previousColour.view() != VK_NULL_HANDLE, skyLayerLights.size());
    }
    /// UTA-0452: overlayPixels holds exactly `pixels` black texels, then `pixels` white.
    [[nodiscard]] Result<void> holdOverlayPixels(std::uint64_t pixels);
    /// One view of `bundle` from `camera`, presented to `image` when there is
    /// one. With `skyFace`, UTA-0163's capture: drawn at scale 1 with no sky, and
    /// the target's central square copied into that face of the sky texture.
    /// With `mirror`, UTA-0299's: the room reflected in that mirror, copied to
    /// mirrorImage.
    Result<void> drawView(const ubundle::Bundle& bundle, const Camera& camera, std::optional<std::uint32_t> image,
                          std::optional<std::uint32_t> skyFace, std::optional<std::uint32_t> mirror = std::nullopt,
                          std::optional<std::uint32_t> roomFace = std::nullopt);

    // drawView's steps, in the order it takes them.
    [[nodiscard]] double scaleFor(bool skyFace, const TierSettings& settings) const;
    [[nodiscard]] gpu::FrameData frameDataOf(const ubundle::Bundle& bundle, const Camera& camera, VkExtent2D region,
                                             const ViewMatrices& matrices, double seconds, bool skyFace);
    [[nodiscard]] std::vector<gpu::Mat4> placeObjects(const ubundle::Bundle& bundle);
    [[nodiscard]] ShadowPlan planShadows(const ubundle::Bundle& bundle, std::span<const gpu::Mat4> models);
    [[nodiscard]] SunShadowPlan planSunShadows(const ubundle::Bundle& bundle, std::span<const gpu::Mat4> models,
                                               const gpu::Mat4& viewProj, const Camera& camera);
    void placeLights(gpu::FrameData& frame, std::vector<gpu::Light>& frameLights, const ShadowPlan& plan,
                     const Camera& camera);
    std::uint8_t placeViewZone(gpu::FrameData& frame, const ubundle::Bundle& bundle, const Camera& camera);
    void placeOpenSea(gpu::FrameData& frame, const ubundle::Bundle& bundle, bool skyFace, bool mirrorView);
    void placeSkyLayers(gpu::FrameData& frame, const ubundle::Bundle& bundle, const Camera& camera,
                        VkExtent2D region, bool skyFace);
    [[nodiscard]] FogSetup fogSetupOf(const ubundle::Bundle& bundle, const Camera& camera, VkExtent2D region,
                                      std::span<const gpu::Light> frameLights, std::uint8_t cameraZone, bool skyFace);
    Result<void> uploadFrame(gpu::FrameData& frame, std::span<const gpu::Light> frameLights, const ShadowPlan& plan,
                             const SunShadowPlan& sunShadows);
    Result<void> placeShapes(const gpu::FrameData& frame, const Camera& camera, VkExtent2D region, bool skyFace);
    Result<void> placeCoronas(const ubundle::Bundle& bundle, const Camera& camera, double seconds, bool skyFace);
    Result<void> placeBlasts(const ubundle::Bundle& bundle, const Camera& camera, bool skyFace);
    void recordSkyFaceCopy(VkCommandBuffer commands, VkExtent2D region, std::uint32_t skyFace);
    void recordMirrorCopy(VkCommandBuffer commands, VkExtent2D region);
    void recordRoomFaceCopy(VkCommandBuffer commands, VkExtent2D region, std::uint32_t roomFace);
    void readStats(const ShadowPlan& plan, const SunShadowPlan& sunShadows, std::uint32_t droppedVolumeLights,
                   double scale, const FrameTimes& times, bool skyFace);

    void recordFrame(VkCommandBuffer commands, const ShadowPlan& shadows, const SunShadowPlan& sunShadows,
                     std::span<const gpu::Mat4> models, VkExtent2D region, const gpu::FogConstants& fog);

    // recordFrame's stages, in the order it records them.
    void stampPassEnd(VkCommandBuffer commands, GpuPass pass);
    void recordTiles(VkCommandBuffer commands, Image& atlas, std::span<const TileDraw> tiles,
                     std::span<const gpu::Mat4> models);
    void recordShadowTiles(VkCommandBuffer commands, const ShadowPlan& shadows, std::span<const gpu::Mat4> models);
    void recordSunShadowTiles(VkCommandBuffer commands, const SunShadowPlan& shadows, std::span<const gpu::Mat4> models);
    void recordClusterCulling(VkCommandBuffer commands);
    void recordFogVolume(VkCommandBuffer commands, const gpu::FogConstants& fog);
    [[nodiscard]] SceneTargets prepareSceneTargets(VkCommandBuffer commands, VkExtent2D region);
    void recordDepthPrePass(VkCommandBuffer commands, SceneTargets& targets, VkExtent2D region);
    void recordContact(VkCommandBuffer commands, VkExtent2D region);
    void recordScreenDepth(VkCommandBuffer commands, SceneTargets targets);
    void recordOpaque(VkCommandBuffer commands, const SceneTargets& targets, VkExtent2D region);
    void recordGrass(VkCommandBuffer commands, SceneTargets& targets, VkExtent2D region);
    void recordTranslucent(VkCommandBuffer commands, SceneTargets& targets, VkExtent2D region);
    [[nodiscard]] bool refracts(const DrawItem& item) const;
    [[nodiscard]] bool refractsHere(const DrawItem& item) const;
    [[nodiscard]] PixelRect refractionCopyOf(std::span<const gpu::Mat4> models, const ViewMatrices& matrices,
                                             const Camera& camera, VkExtent2D region) const;
    void recordRefraction(VkCommandBuffer commands, SceneTargets& targets, VkExtent2D region);
    void recordFlames(VkCommandBuffer commands, SceneTargets& targets, VkExtent2D region);
    void recordShapes(VkCommandBuffer commands, SceneTargets& targets, VkExtent2D region);
    void drawShapes(VkCommandBuffer commands, VkExtent2D region, bool depthOnly);
    void recordBlasts(VkCommandBuffer commands, SceneTargets& targets, VkExtent2D region);
    [[nodiscard]] bool skyCaptureLeavesOut(const DrawItem& item, ScenePass pass) const;
    void recordBatches(VkCommandBuffer commands, ScenePass pass, VkExtent2D region);
    void recordBloom(VkCommandBuffer commands, VkExtent2D region);
    void recordMeter(VkCommandBuffer commands, VkExtent2D region);
    void recordBloomLevel(VkCommandBuffer commands, Image& target, VkPipeline pipeline, VkDescriptorSet sourceSet,
                          const Image& source, std::uint32_t mode, std::array<float, 2> drawnShare);
    void recordOutput(VkCommandBuffer commands, VkExtent2D region);
    /// `area` is the top-left part of `target` drawn; empty draws all of it.
    /// `writesFsrInput`: the pass writes FSR 1's gamma 2.0 input, whichever
    /// image that is (PostConstants::upscaleInput).
    void recordFullTargetPass(VkCommandBuffer commands, Image& target, VkPipeline pipeline, VkDescriptorSet set,
                              bool writesFsrInput, VkExtent2D region, VkExtent2D area = {});
};

/// Every target the window's size decides. SS 4.3's resize rebuilds them.
Result<void> Renderer::Impl::createTargets() {
    const std::uint32_t w = config.width, h = config.height;
    // UTA-0163: a transfer source too, for the sky's faces.
    UTA_TRY(hdr, Image::create(*gpu, {HDR_FORMAT, w, h, 1,
                                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                          VK_IMAGE_USAGE_TRANSFER_SRC_BIT}));
    UTA_TRY(velocity, Image::create(*gpu, {VELOCITY_FORMAT, w, h, 1,
                                           VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT}));
    // UTA-0273 SS 4.3: sampled by the refracting water, where the tier has it.
    // UTA-0511: and by the coronas, at every tier that draws them, which is
    // every tier; UTA-0470's blasts and UTA-0291's embers rely on that.
    const bool refracting = enabled(Feature::WaterRefraction, tier);
    const bool depthSampled = refracting || enabled(Feature::Coronas, tier);
    const bool tracing = roomReflectionsEnabled() && enabled(Feature::ScreenReflections, tier);
    UTA_TRY(depth, Image::create(*gpu, {DEPTH_FORMAT, w, h, 1,
                                        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                                            | (tracing ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : VkImageUsageFlags{0})
                                            | (depthSampled ? VK_IMAGE_USAGE_SAMPLED_BIT : VkImageUsageFlags{0})}));
    previousProjection.reset();
    if (tracing) {
        constexpr VkImageUsageFlags copy = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        UTA_TRY(screenDepth, Image::create(*gpu, {DEPTH_FORMAT, w, h, 1,
                                                  copy | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT}));
        UTA_TRY(previousDepth, Image::create(*gpu, {DEPTH_FORMAT, w, h, 1, copy}));
        const auto levels = std::min(SCREEN_MIPS, static_cast<std::uint32_t>(std::bit_width(std::max(w, h))));
        UTA_TRY(previousColour, Image::create(*gpu, {HDR_FORMAT, w, h, levels, copy | VK_IMAGE_USAGE_TRANSFER_SRC_BIT}));
    }
    if (refracting) {
        UTA_TRY(sceneCopy, Image::create(*gpu, {HDR_FORMAT, w, h, 1,
                                                VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT}));
    }
    if (enabled(Feature::ContactShade, tier)) {
        UTA_TRY(contact, Image::create(*gpu, {CONTACT_FORMAT, (w + 1) / 2, (h + 1) / 2, 1,
                                              VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT}));
    }
    UTA_TRY(output, Image::create(*gpu, {OUTPUT_FORMAT, w, h, 1,
                                         VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT}));
    // UTA-0053: the emission target at the output's size, and the bloom chain
    // from half that down.
    const VkImageUsageFlags bloomUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    UTA_TRY(emission, Image::create(*gpu, {HDR_FORMAT, w, h, 1, bloomUsage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT}));
    if (config.eyeAdaptation) {
        // Sampled by nothing: Image makes a view, which some such use must allow.
        UTA_TRY(meterImage, Image::create(*gpu, {HDR_FORMAT, METER_WIDTH, METER_HEIGHT, 1,
                                                 VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                                     VK_IMAGE_USAGE_SAMPLED_BIT}));
    }
    for (std::size_t k = 0; k < BLOOM_LEVELS; ++k) {
        UTA_TRY(bloom[k], Image::create(*gpu, {HDR_FORMAT, std::max<std::uint32_t>(1, w >> (k + 1)),
                                               std::max<std::uint32_t>(1, h >> (k + 1)), 1, bloomUsage}));
    }
    // UTA-0154: at the output's size, so a change of scale makes no image
    // (UTA-0051 SS 4.4).
    const VkImageUsageFlags passUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    const bool scaling = config.dynamicResolution || config.fixedRenderScale;
    if (scaling || antiAliasing) {
        UTA_TRY(upscaleInput, Image::create(*gpu, {DISPLAY_FORMAT, w, h, 1, passUsage}));
    }
    if (scaling) {
        UTA_TRY(upscaled, Image::create(*gpu, {DISPLAY_FORMAT, w, h, 1, passUsage}));
    }
    if (scaling && antiAliasing) {
        UTA_TRY(antialiased, Image::create(*gpu, {DISPLAY_FORMAT, w, h, 1, passUsage}));
    }
    return {};
}

/// SS 4.8: one depth atlas for every shadowing light. No window decides its
/// size, so a resize keeps it and the tiles cached in it. Moved to its sampled
/// layout at once; no tile is read before a frame has drawn it.
Result<void> Renderer::Impl::createShadowAtlas() {
    const std::uint32_t side = shadowPlanner.detail().atlasSize; // UTA-0175: the tier's
    UTA_TRY(shadowAtlas, depthAtlas(side, side));
    return {};
}

Result<void> Renderer::Impl::createSunShadowAtlas() {
    const bool on = sunShadowPlanner.any() && enabled(Feature::MoverSunShadows, tier);
    UTA_TRY(sunShadowAtlas, on ? depthAtlas(SUN_SHADOW_GRID[0] * SUN_SHADOW_TILE, SUN_SHADOW_GRID[1] * SUN_SHADOW_TILE)
                               : depthAtlas(1, 1));
    return {};
}

Result<void> Renderer::Impl::createRoomPictures(const ubundle::Bundle& bundle, ProbeTable& table) {
    RoomViews views;
    if (roomReflectionsEnabled())
        views = roomViewsOf(bundle, [this](const std::string& id) { return materials->isGlossy(materials->indexOf(id)); });
    for (std::size_t i = 0; i < views.roomOf.size(); ++i) table.probes[i].reach[6] = static_cast<float>(views.roomOf[i]);
    roomViews = std::move(views.rooms);
    roomsReady = false;
    roomsPending = !roomViews.empty();
    ImageDesc desc{HDR_FORMAT, 1, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, 1};
    if (roomsPending) {
        desc.width = desc.height = ROOM_FACE_SIZE;
        desc.mipLevels = ROOM_MIPS;
        desc.usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT; // each level is halved from the one before
        desc.cubes = static_cast<std::uint32_t>(roomViews.size());
    }
    UTA_TRY(roomPictures, Image::create(*gpu, desc));
    return gpu->run([&](VkCommandBuffer commands) {
        roomPictures.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    });
}

Result<void> Renderer::Impl::captureRooms(const ubundle::Bundle& bundle) {
    const auto started = std::chrono::steady_clock::now();
    // The light clock stands at 0, so a level's pictures are the same however
    // long it took to load.
    const std::optional<double> pinned = std::exchange(pinnedLightSeconds, 0.0);
    roomCapturing = true;
    mirrorShown.reset();
    Result<void> drawnAll;
    for (std::uint32_t face = 0; drawnAll && face < 6 * roomViews.size(); ++face) {
        const SkyView from{.location = roomViews[face / 6].eye};
        const Camera camera = skyFaceCamera(from, face % 6, config.width, config.height);
        drawnAll = beginSlot();
        if (drawnAll) drawnAll = drawView(bundle, camera, std::nullopt, std::nullopt, std::nullopt, face);
    }
    roomCapturing = false;
    pinnedLightSeconds = pinned;
    previousViewProj.reset(); // the faces' views are not the player's last
    previousFlameSeconds.reset();
    fogFrames = 0;
    UTA_CHECK(drawnAll);
    UTA_CHECK(finishAll());
    UTA_CHECK(gpu->run([&](VkCommandBuffer commands) { blurMips(commands, roomPictures); }));
    // Cleared once every face is in, so a failed face is drawn again.
    roomsPending = false;
    roomsReady = true;
    UTA_LOG(logRender, LogLevel::Info, "pictures of {} rooms for shiny surfaces, in {:.0f} ms", roomViews.size(),
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
    return {};
}

Result<Image> Renderer::Impl::depthAtlas(std::uint32_t width, std::uint32_t height) {
    Image atlas;
    UTA_TRY(atlas, Image::create(*gpu, {DEPTH_FORMAT, width, height, 1,
                                        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
                                            | VK_IMAGE_USAGE_TRANSFER_DST_BIT}));
    // Cleared to the far plane, which shadows nothing, so no tile is ever read
    // holding whatever the allocation held.
    UTA_CHECK(gpu->run([&](VkCommandBuffer commands) {
        atlas.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        const VkClearDepthStencilValue far{1.0f, 0};
        const VkImageSubresourceRange depth{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
        vkCmdClearDepthStencilImage(commands, atlas.handle(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &far, 1, &depth);
        atlas.transition(commands, VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL);
    }));
    return atlas;
}

Result<void> Renderer::Impl::createSamplers() {
    VkSamplerCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    info.magFilter = VK_FILTER_LINEAR;
    info.minFilter = VK_FILTER_LINEAR;
    info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    info.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    info.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    // SS 4.11: this item renders at output resolution and applies no mip bias.
    info.mipLodBias = 0.0f;
    info.maxLod = VK_LOD_CLAMP_NONE;
    // UTA-0461: without it textureGrad takes the long axis's level, and a
    // floor seen at a grazing angle blurs.
    info.anisotropyEnable = gpu->materialAnisotropy() > 1 ? VK_TRUE : VK_FALSE;
    info.maxAnisotropy = gpu->materialAnisotropy();
    UTA_CHECK(created(vkCreateSampler(gpu->device(), &info, nullptr, &materialSampler), materialSampler, "vkCreateSampler"));
    info.anisotropyEnable = VK_FALSE; // the samplers below read screen-sized images
    info.maxAnisotropy = 1;
    if (previousColour.view() != VK_NULL_HANDLE) {
        info.addressModeU = info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        UTA_CHECK(created(vkCreateSampler(gpu->device(), &info, nullptr, &historySampler), historySampler,
                          "vkCreateSampler (screen reflections)"));
    }

    info.magFilter = VK_FILTER_NEAREST;
    info.minFilter = VK_FILTER_NEAREST;
    info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    info.maxLod = 0.0f;
    UTA_CHECK(created(vkCreateSampler(gpu->device(), &info, nullptr, &nearestSampler), nearestSampler, "vkCreateSampler"));

    // UTA-0053: the bloom chain filters, and never wraps past an edge.
    info.magFilter = VK_FILTER_LINEAR;
    info.minFilter = VK_FILTER_LINEAR;
    UTA_CHECK(created(vkCreateSampler(gpu->device(), &info, nullptr, &bloomSampler), bloomSampler, "vkCreateSampler"));

    info.magFilter = VK_FILTER_LINEAR;
    info.minFilter = VK_FILTER_LINEAR;
    info.compareEnable = VK_TRUE;
    info.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    info.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    return created(vkCreateSampler(gpu->device(), &info, nullptr, &shadowSampler), shadowSampler, "vkCreateSampler");
}

Result<void> Renderer::Impl::createPassTimes() {
    std::uint32_t familyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu->physical(), &familyCount, nullptr);
    std::vector<VkQueueFamilyProperties> families(familyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu->physical(), &familyCount, families.data());
    const std::uint32_t validBits = families.at(gpu->queueFamily()).timestampValidBits;
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(gpu->physical(), &properties);
    if (config.ignoreTimestamps || validBits == 0 || !(properties.limits.timestampPeriod > 0)) {
        UTA_LOG(logRender, LogLevel::Info, "the queue keeps no timestamps, so no step of a frame is timed");
        return {};
    }
    timestampNanoseconds = properties.limits.timestampPeriod;
    timestampMask = validBits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << validBits) - 1;
    VkQueryPoolCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = (GPU_PASS_COUNT + 1) * FRAMES_IN_FLIGHT; // UTA-0653: a range a slot
    return created(vkCreateQueryPool(gpu->device(), &info, nullptr, &passTimes), passTimes, "vkCreateQueryPool");
}

Result<void> Renderer::Impl::createMirrorImage() {
    mirrorImage = Image{};
    mirrorShown.reset();
    if (!geometry || geometry->mirrors.empty() || !enabled(Feature::Mirrors, tier)) return {};
    const double share = mirrorScaleOf(tier);
    const auto sized = [share](std::uint32_t full) {
        return std::max<std::uint32_t>(1, static_cast<std::uint32_t>(std::ceil(share * full)));
    };
    UTA_TRY(mirrorImage, Image::create(*gpu, {HDR_FORMAT, sized(config.width), sized(config.height), 1,
                                              VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT}));
    UTA_CHECK(gpu->run([this](VkCommandBuffer commands) {
        mirrorImage.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }));
    if (mirrorQueries != VK_NULL_HANDLE) return {};
    VkQueryPoolCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    info.queryType = VK_QUERY_TYPE_OCCLUSION;
    info.queryCount = MIRROR_QUERIES * FRAMES_IN_FLIGHT;
    return created(vkCreateQueryPool(gpu->device(), &info, nullptr, &mirrorQueries), mirrorQueries, "vkCreateQueryPool");
}

std::optional<std::uint32_t> Renderer::Impl::chooseMirror(const Camera& camera) {
    if (mirrorImage.view() == VK_NULL_HANDLE || config.lightTerms) return std::nullopt;
    const gpu::Mat4 view = viewOf(camera);
    // A cut -- a jump or a sharp turn since the last frame, or a new level --
    // leaves the last answers about another view.
    constexpr double JUMP = 512;
    constexpr double SHARP_TURN = 0.8; // the cosine
    bool cut = !mirrorCamera || mirrorSeen.size() != geometry->mirrors.size();
    if (!cut) {
        const gpu::Mat4 before = viewOf(*mirrorCamera);
        double moved = 0, facing = 0;
        for (std::size_t a = 0; a < 3; ++a) {
            const double step = static_cast<double>(camera.location[a]) - static_cast<double>(mirrorCamera->location[a]);
            moved += step * step;
            facing += static_cast<double>(view[a * 4 + 2]) * static_cast<double>(before[a * 4 + 2]);
        }
        cut = moved > JUMP * JUMP || facing < SHARP_TURN;
    }
    if (cut) {
        mirrorSeen.assign(geometry->mirrors.size(), true);
        mirrorCut = frameIndex;
    }
    mirrorCamera = camera;

    const gpu::Mat4 viewProj = multiply(projectionOf(camera, config.width, config.height), view);
    std::optional<std::uint32_t> best;
    double most = 0;
    for (std::size_t i = 0; i < geometry->mirrors.size(); ++i) {
        if (!mirrorSeen[i]) continue;
        const double weight = mirrorWeight(geometry->mirrors[i], camera.location, viewProj);
        if (weight <= most) continue;
        most = weight;
        best = static_cast<std::uint32_t>(i);
    }
    return best;
}

Result<void> Renderer::Impl::createSlots() {
    const VkDevice device = gpu->device();
    for (FrameSlot& frameSlot : slots) {
        VkCommandBufferAllocateInfo allocate{};
        allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocate.commandPool = gpu->commandPool();
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        UTA_CHECK(check(vkAllocateCommandBuffers(device, &allocate, &frameSlot.commands), "vkAllocateCommandBuffers"));
        VkFenceCreateInfo fenceInfo{};
        fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        UTA_CHECK(created(vkCreateFence(device, &fenceInfo, nullptr, &frameSlot.fence), frameSlot.fence,
                          "vkCreateFence"));
        if (swapchain) {
            VkSemaphoreCreateInfo semaphoreInfo{};
            semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
            UTA_CHECK(created(vkCreateSemaphore(device, &semaphoreInfo, nullptr, &frameSlot.acquired),
                              frameSlot.acquired, "vkCreateSemaphore"));
        }
    }
    return {};
}

Result<void> Renderer::Impl::renewAcquired() {
    const VkDevice device = gpu->device();
    UTA_CHECK(check(vkDeviceWaitIdle(device), "vkDeviceWaitIdle"));
    vkDestroySemaphore(device, std::exchange(slot().acquired, VK_NULL_HANDLE), nullptr);
    VkSemaphoreCreateInfo semaphoreInfo{};
    semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    return created(vkCreateSemaphore(device, &semaphoreInfo, nullptr, &slot().acquired), slot().acquired,
                   "vkCreateSemaphore");
}

Result<void> Renderer::Impl::finishSlot(std::uint32_t index) {
    FrameSlot& frameSlot = slots[index];
    if (!frameSlot.pending) return {};
    const FrameSlot::Pending pending = *frameSlot.pending;
    // Cleared first: a failed wait poisons the Gpu (UTA-0442), and the frame
    // is not waited for twice.
    frameSlot.pending.reset();
    UTA_CHECK(gpu->wait(frameSlot.fence));

    FinishedFrame finished;
    finished.frame = pending.frame;
    // SS 6: how many clusters dropped lights past their cap, read back from the
    // pass that decided. One sequential copy out of the mapping: where the GPU
    // offers no cached type, each read of it is uncached (UTA-0209).
    std::array<std::uint32_t, gpu::CLUSTER_COUNT> counts{};
    std::memcpy(counts.data(), frameSlot.clusterCounts.mapped(), sizeof(counts));
    for (const std::uint32_t count : counts)
        if ((count & gpu::CLUSTER_OVERFLOW) != 0) ++finished.overflowedClusters;
    using Milliseconds = std::chrono::duration<double, std::milli>;
    finished.milliseconds = Milliseconds(std::chrono::steady_clock::now() - pending.submitted).count();
    if (passTimes != VK_NULL_HANDLE) {
        // UTA-0351: the frame has finished, so every bound is written.
        std::array<std::uint64_t, GPU_PASS_COUNT + 1> ticks{};
        const VkResult read = vkGetQueryPoolResults(
            gpu->device(), passTimes, index * static_cast<std::uint32_t>(GPU_PASS_COUNT + 1), GPU_PASS_COUNT + 1,
            sizeof(ticks), ticks.data(), sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
        if (read == VK_SUCCESS) {
            const auto between = [&](std::size_t from, std::size_t to) {
                return static_cast<double>((ticks[to] - ticks[from]) & timestampMask) * timestampNanoseconds / 1e6;
            };
            for (std::size_t pass = 0; pass < GPU_PASS_COUNT; ++pass)
                finished.passMilliseconds[pass] = between(pass, pass + 1);
            finished.passesTimed = true;
            // UTA-0653 SS 4.4: the GPU's own time, the whole frame's work.
            finished.milliseconds = between(0, GPU_PASS_COUNT);
        }
    }
    // UTA-0299: a mirrored view is part of the frame after it, so what steers
    // and what is reported is what the player waits for.
    if (pending.mirrorView) {
        mirrorMilliseconds = finished.milliseconds;
        mirrorPassMilliseconds = finished.passMilliseconds;
        return {};
    }
    finished.milliseconds += std::exchange(mirrorMilliseconds, 0);
    for (std::size_t pass = 0; pass < GPU_PASS_COUNT; ++pass)
        finished.passMilliseconds[pass] += std::exchange(mirrorPassMilliseconds[pass], 0);
    if (pending.mirrorsAsked != 0 && pending.frame >= mirrorCut) {
        // A mirror is seen where any batch of it is, or one was not asked.
        std::vector<bool> seen(mirrorSeen.size(), false);
        for (const DrawItem& item : geometry->draws) {
            if (item.mirror >= seen.size()) continue;
            std::uint32_t samples = 1;
            if (item.mirrorQuery < MIRROR_QUERIES && (pending.mirrorsAsked >> item.mirrorQuery & 1u) != 0
                && vkGetQueryPoolResults(gpu->device(), mirrorQueries, index * MIRROR_QUERIES + item.mirrorQuery, 1,
                                         sizeof(samples), &samples, sizeof(samples), VK_QUERY_RESULT_WAIT_BIT)
                       != VK_SUCCESS)
                samples = 1;
            if (samples != 0) seen[item.mirror] = true;
        }
        mirrorSeen = std::move(seen);
    }

    stats.gpuFrame = finished.frame;
    stats.frameMilliseconds = finished.milliseconds;
    stats.overflowedClusters = finished.overflowedClusters;
    stats.passMilliseconds = finished.passMilliseconds;
    stats.passesTimed = finished.passesTimed;
    if (pending.steers) {
        averagedMilliseconds = averagedMilliseconds == 0 ? finished.milliseconds
                                                         : averagedMilliseconds * 0.8 + finished.milliseconds * 0.2;
        stats.steeringMilliseconds = averagedMilliseconds;
        renderScale = nextRenderScale(renderScale, averagedMilliseconds, settingsOf(tier));
    }
    if (pending.metered && pending.frame >= eyeFrom) { // UTA-0300: seen a frame or two late, which no eye notices
        std::vector<std::uint16_t> texels(std::size_t{METER_WIDTH} * METER_HEIGHT * 4);
        std::memcpy(texels.data(), frameSlot.meter.mapped(), texels.size() * sizeof(std::uint16_t));
        if (const std::optional<double> level = sceneLevel(texels)) {
            const auto since = eyeSaw ? pending.submitted - *eyeSaw : std::chrono::steady_clock::duration{};
            eye.see(*level, std::chrono::duration<double>(since).count());
            eyeSaw = pending.submitted;
        }
    }
    // A caller that never takes them, as the game does not, keeps the newest.
    constexpr std::size_t KEPT = 65536;
    if (finishedFrames.size() >= 2 * KEPT)
        finishedFrames.erase(finishedFrames.begin(), finishedFrames.end() - KEPT);
    finishedFrames.push_back(finished);
    return {};
}

Result<void> Renderer::Impl::finishAll() {
    // The slot after the current one holds the older frame.
    for (std::uint32_t step = 1; step <= FRAMES_IN_FLIGHT; ++step)
        UTA_CHECK(finishSlot((slotIndex + step) % FRAMES_IN_FLIGHT));
    return {};
}

Result<void> Renderer::Impl::createStandIns() {
    const VkBufferUsageFlags storage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    // SS 4.6: the grid is fixed, so its buffers are sized once. The counts are
    // read back each frame for SS 6's overflow count; the indices only the GPU
    // touches (UTA-0209).
    // UTA-0586: each cluster's list, then its two words of scattering slots.
    UTA_TRY(clusterIndices,
            Buffer::create(*gpu, sizeof(std::uint32_t) * gpu::CLUSTER_COUNT * (gpu::CLUSTER_CAPACITY + 2), storage,
                           BufferMemory::Device));
    for (FrameSlot& frameSlot : slots) {
        UTA_TRY(frameSlot.frameData, Buffer::create(*gpu, sizeof(gpu::FrameData), storage, BufferMemory::HostWrite));
        UTA_TRY(frameSlot.clusterCounts,
                Buffer::create(*gpu, sizeof(std::uint32_t) * gpu::CLUSTER_COUNT, storage, BufferMemory::HostRead));
        if (config.eyeAdaptation) {
            constexpr VkDeviceSize METER_BYTES = VkDeviceSize{METER_WIDTH} * METER_HEIGHT * 4 * sizeof(std::uint16_t);
            UTA_TRY(frameSlot.meter,
                    Buffer::create(*gpu, METER_BYTES, VK_BUFFER_USAGE_TRANSFER_DST_BIT, BufferMemory::HostRead));
        }
        UTA_TRY(frameSlot.clusterBounds, Buffer::create(*gpu, sizeof(gpu::ClusterBounds) * gpu::CLUSTER_COUNT,
                                                        storage, BufferMemory::HostWrite));
        // UTA-0015 SS 4.4: VOLUME_LIGHTS, sized for its capacity.
        UTA_TRY(frameSlot.volumeLightIndices, Buffer::create(*gpu, sizeof(std::uint32_t) * VOLUME_LIGHT_CAPACITY,
                                                             storage, BufferMemory::HostWrite));
    }
    return {};
}

/// UTA-0015 SS 4.3: no window decides the grid, so a resize keeps both images.
/// Cleared once to no fog, which is all a tier below the fog's ever reads.
Result<void> Renderer::Impl::createFogVolumes() {
    const bool on = enabled(Feature::VolumetricFog, tier);
    const ImageDesc desc{VK_FORMAT_R16G16B16A16_SFLOAT,
                         on ? FOG_GRID[0] : 1,
                         on ? FOG_GRID[1] : 1,
                         1,
                         VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                             | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                         on ? FOG_GRID[2] : 1};
    UTA_TRY(fogScattering, Image::create(*gpu, desc));
    UTA_TRY(fogIntegrated, Image::create(*gpu, desc));
    UTA_TRY(fogHistory, Image::create(*gpu, desc));
    const std::uint32_t hazeSide = on ? shadowPlanner.detail().atlasSize / HAZE_SHADOW_STEP : 1;
    UTA_TRY(hazeShadow, Image::create(*gpu, {VK_FORMAT_R32_SFLOAT, hazeSide, hazeSide, 1,
                                             VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT}));
    return gpu->run([&](VkCommandBuffer commands) {
        const VkClearColorValue noFog{{0.0f, 0.0f, 0.0f, 1.0f}};
        const VkImageSubresourceRange everything{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        for (Image* image : {&fogScattering, &fogIntegrated, &fogHistory}) {
            image->transition(commands, VK_IMAGE_LAYOUT_GENERAL);
            vkCmdClearColorImage(commands, image->handle(), VK_IMAGE_LAYOUT_GENERAL, &noFog, 1, &everything);
        }
        // The far plane, as the atlas is cleared: no tile is read before a
        // frame has drawn it, and then copied it.
        const VkClearColorValue far{{1.0f, 0.0f, 0.0f, 0.0f}};
        hazeShadow.transition(commands, VK_IMAGE_LAYOUT_GENERAL);
        vkCmdClearColorImage(commands, hazeShadow.handle(), VK_IMAGE_LAYOUT_GENERAL, &far, 1, &everything);
    });
}

/// UTA-0164 SS 4.5 and UTA-0326 SS 4.5: an atlas as one R8 image of one
/// level, through a staging buffer.
Result<void> Renderer::Impl::uploadAtlas(Image& image, std::uint32_t width, std::uint32_t height,
                                         std::span<const std::uint8_t> texels) {
    // A Bundle built in memory has not been through ubundle::read's checks.
    if (width == 0 || height == 0 || texels.size() != std::size_t{width} * height)
        return fail(ErrorCode::InvalidArgument,
                    std::format("an atlas of {}x{} holds {} texels", width, height, texels.size()));
    UTA_TRY(image, Image::create(*gpu, {VK_FORMAT_R8_UNORM, width, height, 1,
                                        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT}));
    UTA_TRY(Buffer staging, Buffer::create(*gpu, texels.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                           BufferMemory::HostWrite));
    std::memcpy(staging.mapped(), texels.data(), texels.size());
    return gpu->run([&](VkCommandBuffer commands) {
        image.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {width, height, 1};
        vkCmdCopyBufferToImage(commands, staging.handle(), image.handle(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                               &copy);
        image.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    });
}

/// UTA-0326 SS 4.5: SMSK's charts and pairs, each pair's light as its index in
/// the frame's light buffer and a pair whose light the frame does not draw left
/// out; then its atlas. With no SMSK, one zero record each and no atlas.
/// What this reads from the bundle, shapeOf samples too.
Result<void> Renderer::Impl::uploadShadowMask(const ubundle::Bundle& bundle) {
    shadowMask = Image{};
    nearLights.clear();
    std::vector<gpu::MaskChart> charts;
    std::vector<gpu::MaskPair> pairs;
    if (bundle.shadowMask) {
        const ubundle::ShadowMask& mask = *bundle.shadowMask;
        const std::vector<std::uint32_t> drawn = drawnIndices(bundle);
        nearLights.assign(directLights(bundle).size(), false);
        for (const ubundle::MaskChart& chart : mask.charts) {
            if (std::uint64_t{chart.firstPair} + chart.pairCount > mask.pairs.size())
                return fail(ErrorCode::InvalidArgument, "an SMSK chart's pairs pass the end of its pairs");
            gpu::MaskChart placed{static_cast<std::uint32_t>(pairs.size()), 0, chart.width, chart.height};
            for (std::uint32_t k = chart.firstPair; k < chart.firstPair + chart.pairCount; ++k) {
                const ubundle::MaskPair& pair = mask.pairs[k];
                if (pair.light >= drawn.size())
                    return fail(ErrorCode::InvalidArgument,
                                std::format("an SMSK pair names light {} of LITE's {}", pair.light, drawn.size()));
                if (drawn[pair.light] == gpu::NONE) continue;
                pairs.push_back({drawn[pair.light], pair.x, pair.y, pair.moverReach});
                if (pair.moverReach != 0) nearLights[drawn[pair.light]] = true;
                ++placed.pairCount;
            }
            charts.push_back(placed);
        }
        UTA_CHECK(uploadAtlas(shadowMask, mask.width, mask.height, mask.texels));
    }
    if (charts.empty()) charts.push_back({});
    if (pairs.empty()) pairs.push_back({});
    UTA_TRY(maskCharts, Buffer::upload(*gpu, std::as_bytes(std::span(charts)), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
    UTA_TRY(maskPairs, Buffer::upload(*gpu, std::as_bytes(std::span(pairs)), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
    return {};
}

/// What this reads from the bundle, shapeOf samples too.
Result<void> Renderer::Impl::upload(const ubundle::Bundle& bundle) {
    forgetScene(); // UTA-0300
    geometry.reset();
    materials.reset();
    // Before the walks below, which trust them.
    if (bundle.geometry) UTA_CHECK(checkIndices(*bundle.geometry, "GEOM"));
    // UTA-0280 and UTA-0279: which liquids hurt and which are water, known
    // before the materials that say so are uploaded; each point's material is
    // its place in `reacting` until then.
    std::vector<std::string> reacting;
    Reactions reactions = reactionsOf(bundle, [&reacting](const std::string& id) {
        reacting.push_back(id);
        return static_cast<std::uint32_t>(reacting.size() - 1);
    });
    std::unordered_map<std::string, std::uint32_t> liquidPlaces;
    for (const std::string& id : safeWaters(bundle)) liquidPlaces[id] = gpu::LIQUID_PLACE_WATER;
    for (const std::string& id : reacting) liquidPlaces[id] = gpu::LIQUID_PLACE_HARMFUL;
    // UTA-0686: a recipe's word on a liquid goes before the rule. Not acid
    // keeps its paint, or stays water where it is that.
    if (bundle.materials)
        for (const ubundle::MaterialRecord& record : *bundle.materials) {
            if (!record.acid) continue;
            std::uint32_t& place = liquidPlaces[record.id];
            if (*record.acid) place = gpu::LIQUID_PLACE_ACID;
            else if (place == gpu::LIQUID_PLACE_HARMFUL) place = gpu::LIQUID_PLACE_NONE;
        }
    UTA_TRY(MaterialSet uploadedMaterials,
            MaterialSet::upload(*gpu, bundle, config.showMissingMaterials, liquidPlaces));
    materials.emplace(std::move(uploadedMaterials));
    // UTA-0163: a level with a sky takes one texture more, its faces.
    skyView = skyViewOf(bundle);
    // UTA-0164 SS 4.5: and one more for its occlusion atlas, from the tier up.
    const bool occluded = bundle.occlusion.has_value() && enabled(Feature::AmbientOcclusion, tier);
    // UTA-0326 SS 4.5: and one more for its shadow mask, at every tier.
    // UTA-0337: and one more for each sky layer's light.
    skyLayers = skyView ? skyLayersOf(bundle) : SkyLayers{};
    openSea = openSeaOf(bundle);
    // Before the textures are counted: UTA-0299's mirrored view takes one more.
    UTA_TRY(SceneGeometry uploadedGeometry, SceneGeometry::upload(*gpu, bundle, *materials));
    geometry.emplace(std::move(uploadedGeometry));
    mirrorSeen.clear();
    mirrorCamera.reset();
    UTA_CHECK(createMirrorImage());
    const std::uint32_t textureCount = textureSlotsOf(materials->textures().size(), skyView.has_value(), occluded,
                                                      bundle.shadowMask.has_value(),
                                                      mirrorImage.view() != VK_NULL_HANDLE,
                                                      contact.view() != VK_NULL_HANDLE, previousColour.view() != VK_NULL_HANDLE,
                                                      skyLayers.layers.size())
                                           .count;
    if (textureCount > pipelines->textureCapacity())
        return fail(ErrorCode::InvalidArgument,
                    std::format("the bundle needs {} textures and {} binds at most {}", textureCount, gpu->name(),
                                pipelines->textureCapacity()));
    sky = Image{};
    skyLayerLights.clear();
    skyReady = false;
    skyPending = skyView.has_value();
    if (skyView) {
        const ImageDesc faces{HDR_FORMAT, SKY_FACE_SIZE * SKY_COLUMNS, SKY_FACE_SIZE * SKY_ROWS, 1,
                              VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT};
        UTA_TRY(sky, Image::create(*gpu, faces));
        for (std::size_t i = 0; i < skyLayers.layers.size(); ++i) {
            UTA_TRY(Image light, Image::create(*gpu, faces));
            skyLayerLights.push_back(std::move(light));
        }
        UTA_CHECK(gpu->run([&](VkCommandBuffer commands) {
            sky.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            for (Image& light : skyLayerLights) light.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }));
    }
    occlusion = Image{};
    if (occluded)
        UTA_CHECK(uploadAtlas(occlusion, bundle.occlusion->width, bundle.occlusion->height, bundle.occlusion->texels));
    UTA_CHECK(uploadShadowMask(bundle));
    const std::vector<gpu::Light> uploaded = drawnLights(bundle, 0.0);
    // UTA-0015 SS 4.5: room for the flashlight after the bundle's lights, then
    // UTA-0470's flashes.
    const std::size_t lightCount = uploaded.size() + 1 + MAX_FLASHES;
    for (FrameSlot& frameSlot : slots) {
        UTA_TRY(frameSlot.objects, Buffer::create(*gpu, sizeof(gpu::Object) * geometry->objectCount,
                                                  VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, BufferMemory::HostWrite));
        UTA_TRY(frameSlot.lights, Buffer::create(*gpu, sizeof(gpu::Light) * lightCount,
                                                 VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, BufferMemory::HostWrite));
    }
    lightCapacity = lightCount;
    // UTA-0015 SS 4.4: each drawn light's zone, which decides whether it may glow.
    lightZones.clear();
    const std::size_t zoneCount = bundle.zones ? bundle.zones->size() : 1;
    for (const gpu::Light& light : uploaded)
        lightZones.push_back(bundle.rooms ? ubundle::zoneAt(*bundle.rooms, light.location, zoneCount) : 0);

    // SS 4.7: no LPRB, or an empty one, is a table with no probes, which gives
    // zero indirect everywhere (SS 6).
    ProbeTable table = probeTable(bundle.lightProbes);
    UTA_CHECK(createRoomPictures(bundle, table));
    UTA_TRY(probeCells, Buffer::upload(*gpu, std::as_bytes(std::span(table.cells)), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
    UTA_TRY(probes, Buffer::upload(*gpu, std::as_bytes(std::span(table.probes)), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));
    probeSpacing = table.spacing;
    probeCount = static_cast<std::uint32_t>(table.probes.size());
    probeTableMask = table.tableMask;
    probeLongestRun = table.longestRun;

    // UTA-0156 SS 4.4: a record per ZONE entry, or one zero record with no ZONE,
    // so the binding is never empty and zone 0 always reads. UTA-0089 SS 4.1:
    // each says whether the level's own geometry has a sky window in it; a
    // mover's does not count.
    std::vector<gpu::Zone> zoneRecords;
    outdoorExtent = 0;
    if (bundle.zones) {
        const std::vector<std::uint8_t> sky =
            bundle.geometry ? zonesSeeingSky(*bundle.geometry, bundle.zones->size())
                            : std::vector<std::uint8_t>(bundle.zones->size(), 0);
        for (std::size_t i = 0; i < bundle.zones->size(); ++i) {
            const ubundle::Zone& zone = (*bundle.zones)[i];
            zoneRecords.push_back(gpu::Zone{zone.brightness, zone.hue, zone.saturation, sky[i], zone.water});
        }
        if (bundle.geometry) outdoorExtent = urender::outdoorExtent(*bundle.geometry, sky);
    }
    if (zoneRecords.empty()) zoneRecords.push_back(gpu::Zone{});
    UTA_TRY(zones, Buffer::upload(*gpu, std::as_bytes(std::span(zoneRecords)), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));

    // UTA-0263 SS 4.4: each FLAM record whose MATS record has a flame look,
    // which ubundle's validation already guarantees of every one. UTA-0546:
    // with its foot's zone, as each light's above.
    std::vector<gpu::FlameInstance> flameRecords;
    if (bundle.flames)
        for (const ubundle::Flame& flame : *bundle.flames)
            if (const std::uint32_t ramp = materials->rampOf(flame.material); ramp != gpu::NONE)
                flameRecords.push_back({flame.base, flame.width, flame.height, flame.seed, ramp,
                                        bundle.rooms ? ubundle::zoneAt(*bundle.rooms, flame.base, zoneCount) : 0u});
    flameCount = static_cast<std::uint32_t>(flameRecords.size());
    if (flameRecords.empty()) flameRecords.push_back(gpu::FlameInstance{});
    UTA_TRY(flames, Buffer::upload(*gpu, std::as_bytes(std::span(flameRecords)), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));

    // UTA-0280: below Medium no liquid reacts.
    reactionDraws.clear();
    reactionPoints.reset();
    if (!enabled(Feature::LiquidReactions, tier)) reactions = {};
    for (gpu::ReactionPoint& point : reactions.points) point.material = materials->indexOf(reacting[point.material]);
    reactionCells = std::move(reactions.cells);
    if (!reactions.points.empty()) { // braced: UTA_TRY is three statements
        UTA_TRY(reactionPoints, Buffer::upload(*gpu, std::as_bytes(std::span(reactions.points)),
                                               VK_BUFFER_USAGE_VERTEX_BUFFER_BIT));
    }

    // UTA-0293 SS 4.6: below High no clump is uploaded, culled or drawn.
    std::vector<gpu::GrassClump> clumpRecords;
    grassRuns.clear();
    grassDraws.clear();
    if (bundle.grass && bundle.materials && enabled(Feature::Grass, tier)) {
        std::vector<std::uint32_t> materialOf(bundle.materials->size(), gpu::NONE);
        clumpRecords.reserve(bundle.grass->clumps.size());
        for (const ubundle::GrassClump& clump : bundle.grass->clumps) {
            // ubundle's validation keeps `material` inside MATS.
            std::uint32_t& material = materialOf[clump.material];
            if (material == gpu::NONE) material = materials->indexOf((*bundle.materials)[clump.material].id);
            clumpRecords.push_back({clump.base, clump.seed, clump.uv, clump.maskTexel, material, clump.maskChart, {}});
        }
        grassRuns = grassRunsOf(*bundle.grass);
    }
    if (clumpRecords.empty()) clumpRecords.push_back(gpu::GrassClump{});
    UTA_TRY(grass, Buffer::upload(*gpu, std::as_bytes(std::span(clumpRecords)), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT));

    // SS 4.8: no tile shows this bundle's geometry yet, and each light holds at
    // most six faces.
    shadowPlanner.reset();
    // UTA-0163: and the sky's six after them, then UTA-0339's movers' faces.
    shadowFaceCapacity = lightCount * 6 + 6 + SUN_SHADOW_CASTERS;
    for (FrameSlot& frameSlot : slots) { // braced: UTA_TRY is three statements
        UTA_TRY(frameSlot.shadowFaces, Buffer::create(*gpu, sizeof(gpu::ShadowFace) * shadowFaceCapacity,
                                                      VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, BufferMemory::HostWrite));
    }
    moverBounds.clear();
    if (bundle.movers) {
        for (const ubundle::MoverShape& mover : *bundle.movers) {
            Box box{{{INFINITY, INFINITY, INFINITY}, {-INFINITY, -INFINITY, -INFINITY}}};
            for (const ubundle::GeometryVertex& vertex : mover.geometry.vertices)
                for (int axis = 0; axis < 3; ++axis) {
                    box[0][axis] = std::min(box[0][axis], vertex.position[axis]);
                    box[1][axis] = std::max(box[1][axis], vertex.position[axis]);
                }
            // No vertices leaves the box inside out, low above high, which
            // boxReaches' std::clamp may not take: a zero box stands in.
            if (mover.geometry.vertices.empty()) box = {};
            moverBounds.push_back(box);
        }
    }
    sunShadowPlanner.reset(bundle, moverBounds);
    UTA_CHECK(createSunShadowAtlas());
    previousModels.clear();
    plannedModels.clear();
    return writeDescriptors();
}

Result<void> Renderer::Impl::writeDescriptors() {
    const VkDevice device = gpu->device();
    if (pool != VK_NULL_HANDLE) vkDestroyDescriptorPool(device, pool, nullptr);
    pool = VK_NULL_HANDLE;

    const TextureSlots slots = textureSlots();
    const std::uint32_t textureCount = slots.count;
    // UTA-0653: a scene set and a fog set for each slot.
    constexpr std::uint32_t perSlot = FRAMES_IN_FLIGHT;
    const std::array sizes = {
        // The scene set's, then UTA-0015's VOLUME_LIGHTS.
        VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, (gpu::GRASS + 1 + 1) * perSlot},
        // The atlas and the three post sets' sources, then UTA-0053's: bloom in
        // each post set, and one source per bloom step; then UTA-0015's fog
        // volume and UTA-0356's fog history.
        // UTA-0273: the refract set's two. UTA-0053: the FXAA set's two.
        // The textures, atlas, its depths, UTA-0339's atlas, UTA-0301's
        // pictures, fog volume and fog history are each slot's.
        VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                             (textureCount + 7) * perSlot + 3 + 1 + static_cast<std::uint32_t>(BLOOM_LEVELS) + 1 +
                                 (1 + 1) * perSlot + 2 + 2},
        // UTA-0015: the fog set's two images; UTA-0333's haze shadow.
        VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 3 * perSlot},
    };
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    // The scene and fog sets per slot; four post sets, the bloom sources, the
    // refract set.
    poolInfo.maxSets = 2 * perSlot + 4 + 1 + static_cast<std::uint32_t>(BLOOM_LEVELS) + 1;
    poolInfo.poolSizeCount = static_cast<std::uint32_t>(sizes.size());
    poolInfo.pPoolSizes = sizes.data();
    UTA_CHECK(created(vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool), pool, "vkCreateDescriptorPool"));

    VkDescriptorSetVariableDescriptorCountAllocateInfo variable{};
    variable.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO;
    variable.descriptorSetCount = 1;
    variable.pDescriptorCounts = &textureCount;
    const VkDescriptorSetLayout sceneLayout = pipelines->sceneSetLayout();
    VkDescriptorSetAllocateInfo sceneAllocate{};
    sceneAllocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    sceneAllocate.pNext = &variable;
    sceneAllocate.descriptorPool = pool;
    sceneAllocate.descriptorSetCount = 1;
    sceneAllocate.pSetLayouts = &sceneLayout;
    for (FrameSlot& frameSlot : this->slots)
        UTA_CHECK(check(vkAllocateDescriptorSets(device, &sceneAllocate, &frameSlot.sceneSet),
                        "vkAllocateDescriptorSets (scene)"));

    // The post set, then UTA-0154's EASU and RCAS sets and UTA-0053's FXAA set,
    // all one layout.
    std::array<VkDescriptorSetLayout, 4> postLayouts{};
    postLayouts.fill(pipelines->postSetLayout());
    VkDescriptorSetAllocateInfo postAllocate{};
    postAllocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    postAllocate.descriptorPool = pool;
    postAllocate.descriptorSetCount = static_cast<std::uint32_t>(postLayouts.size());
    postAllocate.pSetLayouts = postLayouts.data();
    std::array<VkDescriptorSet, 4> postSets{};
    UTA_CHECK(check(vkAllocateDescriptorSets(device, &postAllocate, postSets.data()), "vkAllocateDescriptorSets (post)"));
    postSet = postSets[0];
    easuSet = postSets[1];
    rcasSet = postSets[2];
    fxaaSet = postSets[3];

    // UTA-0053: one set per bloom source -- the emission target, then each level.
    std::array<VkDescriptorSetLayout, 1 + BLOOM_LEVELS> bloomLayouts{};
    bloomLayouts.fill(pipelines->bloomSetLayout());
    VkDescriptorSetAllocateInfo bloomAllocate = postAllocate;
    bloomAllocate.descriptorSetCount = static_cast<std::uint32_t>(bloomLayouts.size());
    bloomAllocate.pSetLayouts = bloomLayouts.data();
    std::array<VkDescriptorSet, 1 + BLOOM_LEVELS> bloomSources{};
    UTA_CHECK(check(vkAllocateDescriptorSets(device, &bloomAllocate, bloomSources.data()),
                    "vkAllocateDescriptorSets (bloom)"));
    emissionSet = bloomSources[0];
    for (std::size_t k = 0; k < BLOOM_LEVELS; ++k) bloomSets[k] = bloomSources[k + 1];

    // UTA-0015 SS 4.4: the fog stages' own set.
    const VkDescriptorSetLayout fogLayout = pipelines->fogSetLayout();
    VkDescriptorSetAllocateInfo fogAllocate = postAllocate;
    fogAllocate.descriptorSetCount = 1;
    fogAllocate.pSetLayouts = &fogLayout;
    for (FrameSlot& frameSlot : this->slots)
        UTA_CHECK(check(vkAllocateDescriptorSets(device, &fogAllocate, &frameSlot.fogSet),
                        "vkAllocateDescriptorSets (fog)"));

    // UTA-0273 SS 4.3: the refracting water's set 1.
    const VkDescriptorSetLayout refractLayout = pipelines->refractSetLayout();
    VkDescriptorSetAllocateInfo refractAllocate = postAllocate;
    refractAllocate.descriptorSetCount = 1;
    refractAllocate.pSetLayouts = &refractLayout;
    UTA_CHECK(check(vkAllocateDescriptorSets(device, &refractAllocate, &refractSet),
                    "vkAllocateDescriptorSets (refract)"));

    // UTA-0653: everything up to the post sets is written once a slot, each
    // slot's sets naming its own buffers. The infos outlive the update.
    std::vector<VkWriteDescriptorSet> writes;
    std::array<std::array<VkDescriptorBufferInfo, gpu::GRASS + 1>, FRAMES_IN_FLIGHT> bufferInfoSets{};
    std::array<VkDescriptorBufferInfo, FRAMES_IN_FLIGHT> volumeLightInfos{};
    const VkDescriptorImageInfo atlasInfo{shadowSampler, shadowAtlas.view(), VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL};
    // UTA-0296: the same image without the compare.
    const VkDescriptorImageInfo depthsInfo{nearestSampler, shadowAtlas.view(), VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo sunAtlasInfo{shadowSampler, sunShadowAtlas.view(), VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo roomInfo{materialSampler, roomPictures.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    // UTA-0015 SS 4.3: the forward pass samples the integrated image, filtered
    // and clamped as the bloom chain is; the fog stages write both images.
    const VkDescriptorImageInfo fogVolumeInfo{bloomSampler, fogIntegrated.view(), VK_IMAGE_LAYOUT_GENERAL};
    const VkDescriptorImageInfo scatteringInfo{VK_NULL_HANDLE, fogScattering.view(), VK_IMAGE_LAYOUT_GENERAL};
    const VkDescriptorImageInfo integratedInfo{VK_NULL_HANDLE, fogIntegrated.view(), VK_IMAGE_LAYOUT_GENERAL};
    const VkDescriptorImageInfo hazeShadowInfo{VK_NULL_HANDLE, hazeShadow.view(), VK_IMAGE_LAYOUT_GENERAL};
    // UTA-0356: filtered, so a reprojected centre between texels reads both.
    const VkDescriptorImageInfo fogHistoryInfo{bloomSampler, fogHistory.view(), VK_IMAGE_LAYOUT_GENERAL};
    // Each texture written at its TextureSlots index, so this array cannot
    // disagree with the indices drawView hands the shaders.
    std::vector<VkDescriptorImageInfo> textureInfos(textureCount);
    const auto sampled = [this](const Image& image) {
        return VkDescriptorImageInfo{materialSampler, image.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    };
    for (std::size_t i = 0; i < materials->textures().size(); ++i) textureInfos[i] = sampled(materials->textures()[i]);
    if (slots.sky != gpu::NONE) textureInfos[slots.sky] = sampled(sky);
    if (slots.occlusion != gpu::NONE) textureInfos[slots.occlusion] = sampled(occlusion);
    if (slots.shadowMask != gpu::NONE) textureInfos[slots.shadowMask] = sampled(shadowMask);
    if (slots.mirror != gpu::NONE) textureInfos[slots.mirror] = sampled(mirrorImage);
    if (slots.contact != gpu::NONE) textureInfos[slots.contact] = sampled(contact);
    if (slots.screenDepth != gpu::NONE) {
        textureInfos[slots.screenDepth] = {nearestSampler, screenDepth.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        textureInfos[slots.previousDepth] = {nearestSampler, previousDepth.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        textureInfos[slots.previousColour] = {historySampler, previousColour.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    }
    for (std::size_t i = 0; i < skyLayerLights.size(); ++i)
        textureInfos[slots.firstSkyLayerLight + i] = sampled(skyLayerLights[i]);
    for (std::size_t s = 0; s < FRAMES_IN_FLIGHT; ++s) {
    const FrameSlot& frameSlot = this->slots[s];
    const VkDescriptorSet sceneSet = frameSlot.sceneSet;
    const VkDescriptorSet fogSet = frameSlot.fogSet;
    const std::array<const Buffer*, gpu::GRASS + 1> buffers = {
        &frameSlot.frameData,     &frameSlot.objects,       &materials->records(), &frameSlot.lights,
        &frameSlot.clusterCounts, &clusterIndices,          &frameSlot.clusterBounds,
        &probeCells,              &probes,                  &frameSlot.shadowFaces,
        &zones,                   &flames,                  &materials->ramps(),  &materials->liquids(),
        &maskCharts,              &maskPairs,               &grass};
    std::array<VkDescriptorBufferInfo, gpu::GRASS + 1>& bufferInfos = bufferInfoSets[s];
    for (std::uint32_t i = 0; i < buffers.size(); ++i) {
        bufferInfos[i] = {buffers[i]->handle(), 0, VK_WHOLE_SIZE};
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = sceneSet;
        write.dstBinding = i;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &bufferInfos[i];
        writes.push_back(write);
    }

    VkWriteDescriptorSet atlasWrite{};
    atlasWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    atlasWrite.dstSet = sceneSet;
    atlasWrite.dstBinding = gpu::SHADOW_ATLAS;
    atlasWrite.descriptorCount = 1;
    atlasWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    atlasWrite.pImageInfo = &atlasInfo;
    writes.push_back(atlasWrite);

    VkWriteDescriptorSet depthsWrite = atlasWrite;
    depthsWrite.dstBinding = gpu::SHADOW_DEPTHS;
    depthsWrite.pImageInfo = &depthsInfo;
    writes.push_back(depthsWrite);

    VkWriteDescriptorSet sunAtlasWrite = atlasWrite;
    sunAtlasWrite.dstBinding = gpu::SUN_SHADOW_ATLAS;
    sunAtlasWrite.pImageInfo = &sunAtlasInfo;
    writes.push_back(sunAtlasWrite);

    VkWriteDescriptorSet roomWrite = atlasWrite;
    roomWrite.dstBinding = gpu::ROOM_PICTURES;
    roomWrite.pImageInfo = &roomInfo;
    writes.push_back(roomWrite);

    VkWriteDescriptorSet fogVolumeWrite = atlasWrite;
    fogVolumeWrite.dstBinding = gpu::FOG_VOLUME;
    fogVolumeWrite.pImageInfo = &fogVolumeInfo;
    writes.push_back(fogVolumeWrite);
    // The fog set, binding by binding (gpu::FogBinding).
    const auto fogWrite = [&](gpu::FogBinding binding, VkDescriptorType type, const VkDescriptorImageInfo* image) {
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = fogSet;
        write.dstBinding = binding;
        write.descriptorCount = 1;
        write.descriptorType = type;
        write.pImageInfo = image;
        writes.push_back(write);
    };
    fogWrite(gpu::FOG_SCATTERING, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &scatteringInfo);
    fogWrite(gpu::FOG_INTEGRATED, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &integratedInfo);
    fogWrite(gpu::FOG_HAZE_SHADOW, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &hazeShadowInfo);
    fogWrite(gpu::FOG_HISTORY, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &fogHistoryInfo);
    volumeLightInfos[s] = {frameSlot.volumeLightIndices.handle(), 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet volumeLightWrite{};
    volumeLightWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    volumeLightWrite.dstSet = fogSet;
    volumeLightWrite.dstBinding = gpu::FOG_VOLUME_LIGHTS;
    volumeLightWrite.descriptorCount = 1;
    volumeLightWrite.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    volumeLightWrite.pBufferInfo = &volumeLightInfos[s];
    writes.push_back(volumeLightWrite);

    VkWriteDescriptorSet textureWrite{};
    textureWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    textureWrite.dstSet = sceneSet;
    textureWrite.dstBinding = gpu::TEXTURES;
    textureWrite.descriptorCount = textureCount;
    textureWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    textureWrite.pImageInfo = textureInfos.data();
    writes.push_back(textureWrite);
    }

    const VkDescriptorImageInfo hdrInfo{nearestSampler, hdr.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet hdrWrite{};
    hdrWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    hdrWrite.dstSet = postSet;
    hdrWrite.dstBinding = 0;
    hdrWrite.descriptorCount = 1;
    hdrWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    hdrWrite.pImageInfo = &hdrInfo;
    writes.push_back(hdrWrite);

    // UTA-0053: the post pass reads the bloom chain's top level, and each bloom
    // step reads its source.
    const VkDescriptorImageInfo bloomInfo{bloomSampler, bloom[0].view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet bloomWrite = hdrWrite;
    bloomWrite.dstBinding = 1;
    bloomWrite.pImageInfo = &bloomInfo;
    writes.push_back(bloomWrite);
    std::array<VkDescriptorImageInfo, 1 + BLOOM_LEVELS> sourceInfos{};
    sourceInfos[0] = {bloomSampler, emission.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    for (std::size_t k = 0; k < BLOOM_LEVELS; ++k)
        sourceInfos[k + 1] = {bloomSampler, bloom[k].view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    for (std::size_t i = 0; i < sourceInfos.size(); ++i) {
        VkWriteDescriptorSet sourceWrite = hdrWrite;
        sourceWrite.dstSet = i == 0 ? emissionSet : bloomSets[i - 1];
        sourceWrite.pImageInfo = &sourceInfos[i];
        writes.push_back(sourceWrite);
    }

    // UTA-0154: only a renderer that made the upscale images binds them.
    // UTA-0053: EASU reads FXAA's copy where there is one.
    const VkDescriptorImageInfo fxaaInfo{nearestSampler, upscaleInput.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo easuInfo{
        nearestSampler, (antiAliasing ? antialiased : upscaleInput).view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo rcasInfo{nearestSampler, upscaled.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    if (antiAliasing) {
        VkWriteDescriptorSet fxaaWrite = hdrWrite;
        fxaaWrite.dstSet = fxaaSet;
        fxaaWrite.pImageInfo = &fxaaInfo;
        writes.push_back(fxaaWrite);
    }
    if (upscaled.handle() != VK_NULL_HANDLE) {
        VkWriteDescriptorSet easuWrite = hdrWrite;
        easuWrite.dstSet = easuSet;
        easuWrite.pImageInfo = &easuInfo;
        writes.push_back(easuWrite);
        VkWriteDescriptorSet rcasWrite = hdrWrite;
        rcasWrite.dstSet = rcasSet;
        rcasWrite.pImageInfo = &rcasInfo;
        writes.push_back(rcasWrite);
    }

    // UTA-0273 SS 4.3: both read texel by texel, the copy at the pixel whose
    // depth was tested (water.glsl's seeThrough).
    const VkDescriptorImageInfo copyInfo{nearestSampler, sceneCopy.view(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorImageInfo depthInfo{nearestSampler, depth.view(), VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL};
    if (sceneCopy.handle() != VK_NULL_HANDLE) {
        VkWriteDescriptorSet copyWrite = hdrWrite;
        copyWrite.dstSet = refractSet;
        copyWrite.dstBinding = 0;
        copyWrite.pImageInfo = &copyInfo;
        writes.push_back(copyWrite);
    }
    // UTA-0511: the coronas read the depth without the copy.
    if (sceneCopy.handle() != VK_NULL_HANDLE || enabled(Feature::Coronas, tier)) {
        VkWriteDescriptorSet depthWrite = hdrWrite;
        depthWrite.dstSet = refractSet;
        depthWrite.dstBinding = 1;
        depthWrite.pImageInfo = &depthInfo;
        writes.push_back(depthWrite);
    }

    vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
    return {};
}

void Renderer::Impl::recordFrame(VkCommandBuffer commands, const ShadowPlan& shadows, const SunShadowPlan& sunShadows,
                                 std::span<const gpu::Mat4> models, VkExtent2D region, const gpu::FogConstants& fog) {
    // UTA-0351: a timestamp at the frame's start and at each step's end, once
    // everything before it is done. Query k + 1 is step k's end.
    if (passTimes != VK_NULL_HANDLE) {
        vkCmdResetQueryPool(commands, passTimes, firstPassTime(), GPU_PASS_COUNT + 1);
        vkCmdWriteTimestamp2(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, passTimes, firstPassTime());
    }

    mirrorsAsked = 0;
    if (!mirrorView && !skyCapturing && mirrorImage.view() != VK_NULL_HANDLE)
        vkCmdResetQueryPool(commands, mirrorQueries, slotIndex * MIRROR_QUERIES, MIRROR_QUERIES);

    // Fires: UTA-0286 SS 4.4's pictures, before anything samples them.
    materials->recordFireUploads(commands, slotIndex);
    stampPassEnd(commands, GpuPass::Fires);

    recordShadowTiles(commands, shadows, models);
    recordSunShadowTiles(commands, sunShadows, models);
    stampPassEnd(commands, GpuPass::Shadows);

    recordClusterCulling(commands); // 0.
    stampPassEnd(commands, GpuPass::Clusters);

    recordFogVolume(commands, fog); // 0.5.
    stampPassEnd(commands, GpuPass::Fog);

    // 1. The forward pass: the depth pre-pass, then the opaque surfaces.
    SceneTargets targets = prepareSceneTargets(commands, region);
    recordDepthPrePass(commands, targets, region);
    stampPassEnd(commands, GpuPass::Depth);
    recordContact(commands, region);
    if (keepsReflections() && previousProjection) recordScreenDepth(commands, targets);
    stampPassEnd(commands, GpuPass::Contact);
    recordOpaque(commands, targets, region);
    stampPassEnd(commands, GpuPass::Opaque);

    recordGrass(commands, targets, region); // 1.5.
    stampPassEnd(commands, GpuPass::Grass);

    recordTranslucent(commands, targets, region); // 2.
    stampPassEnd(commands, GpuPass::Translucent);

    recordFlames(commands, targets, region); // 2.5.
    recordShapes(commands, targets, region); // 2.75, timed with the flames.
    recordBlasts(commands, targets, region);
    stampPassEnd(commands, GpuPass::Flames);

    if (keepsReflections()) {
        copySceneTarget(commands, depth, previousDepth, region);
        previousDepth.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        copySceneTarget(commands, hdr, previousColour, region);
        blurMips(commands, previousColour);
    }
    if (!mirrorView) recordBloom(commands, region); // 3.
    stampPassEnd(commands, GpuPass::Bloom);

    if (!mirrorView) {
        recordMeter(commands, region);  // 3.5, timed with the output stage.
        recordOutput(commands, region); // 4.
    }
    stampPassEnd(commands, GpuPass::Post);
    static_assert(GPU_PASS_COUNT == static_cast<std::size_t>(GpuPass::Post) + 1, "each GpuPass ends at one stamp above");

    // 5. The UI composite seam.
    if (!mirrorView) compositeUi(commands);
}

void Renderer::Impl::stampPassEnd(VkCommandBuffer commands, GpuPass pass) {
    if (passTimes != VK_NULL_HANDLE)
        vkCmdWriteTimestamp2(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, passTimes,
                             firstPassTime() + static_cast<std::uint32_t>(pass) + 1);
}

/// `tiles` of `atlas`, each cleared and then drawn, the rest of it kept. Run
/// for a level with no geometry too: a plan counts its tiles as drawn, so each
/// is at least cleared, and nothing it says is drawn is left stale.
void Renderer::Impl::recordTiles(VkCommandBuffer commands, Image& atlas, std::span<const TileDraw> tiles,
                                 std::span<const gpu::Mat4> models) {
    if (tiles.empty()) return;
    atlas.transition(commands, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
    VkRenderingAttachmentInfo atlasAttachment{};
    atlasAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    atlasAttachment.imageView = atlas.view();
    atlasAttachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    atlasAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; // the kept tiles stay
    atlasAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo shadowPass{};
    shadowPass.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    shadowPass.renderArea = {{0, 0}, {atlas.desc().width, atlas.desc().height}};
    shadowPass.layerCount = 1;
    shadowPass.pDepthAttachment = &atlasAttachment;
    vkCmdBeginRendering(commands, &shadowPass);
    VkPipeline bound = VK_NULL_HANDLE;
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines->shadowLayout(), 0, 1, &slot().sceneSet, 0,
                            nullptr);
    if (!geometry->draws.empty()) {
        const VkBuffer vertexBuffer = geometry->vertices.handle();
        const VkDeviceSize zero = 0;
        vkCmdBindVertexBuffers(commands, 0, 1, &vertexBuffer, &zero);
        vkCmdBindIndexBuffer(commands, geometry->indices.handle(), 0, VK_INDEX_TYPE_UINT32);
    }
    // UTA-0580: each item's box where its object stands this frame, so a tile
    // records only what its face can see. Recording every item into every
    // redrawn tile took 4 to 9 ms a frame while one mover moved.
    std::vector<Box> boxes;
    boxes.reserve(geometry->draws.size());
    for (const DrawItem& item : geometry->draws) boxes.push_back(worldBox(item.bounds, models[item.objectIndex]));
    // What blocks light: opaque and masked surfaces. A translucent or
    // modulated one lets it through, as ubake's SurfaceRays does (UTA-0271),
    // the sky is not in the level, and UT99's lighting lets light through a
    // non-solid brush (UTA-0168). UTA-0585: only a masked draw has holes to
    // cut, so the rest take a pipeline with no fragment stage, which lets the
    // GPU test depth before shading. Each tile draws the solid casters, then
    // the masked: a tile keeps the nearest depth, whatever the order.
    std::array<std::vector<std::size_t>, 2> casters; // solid, masked
    for (std::size_t k = 0; k < geometry->draws.size(); ++k) {
        const std::uint32_t flags = geometry->draws[k].polyFlags;
        if ((flags & (gpu::PF_TRANSLUCENT | gpu::PF_MODULATED | gpu::PF_NOT_SOLID | gpu::PF_FAKE_BACKDROP)) != 0) continue;
        casters[(flags & gpu::PF_MASKED) != 0 ? 1 : 0].push_back(k);
    }
    const std::array<VkPipeline, 2> casterPipelines{pipelines->shadowSolid(), pipelines->shadow()};
    for (const TileDraw& draw : tiles) {
        const gpu::Mat4& viewProj = draw.viewProj;
        const Box faceBounds = shadowFaceBounds(viewProj);
        const VkRect2D tile{{static_cast<std::int32_t>(draw.tile.x), static_cast<std::int32_t>(draw.tile.y)},
                            {draw.tile.size, draw.tile.size}};
        VkClearAttachment clear{};
        clear.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        clear.clearValue.depthStencil = {1.0f, 0};
        const VkClearRect clearRect{tile, 0, 1};
        vkCmdClearAttachments(commands, 1, &clear, 1, &clearRect);
        const VkViewport tileViewport{static_cast<float>(draw.tile.x), static_cast<float>(draw.tile.y),
                                      static_cast<float>(draw.tile.size), static_cast<float>(draw.tile.size), 0, 1};
        vkCmdSetViewport(commands, 0, 1, &tileViewport);
        vkCmdSetScissor(commands, 0, 1, &tile);
        for (std::size_t group = 0; group < casters.size(); ++group) {
            for (const std::size_t k : casters[group]) {
                const DrawItem& item = geometry->draws[k];
                if (draw.object != gpu::NONE && item.objectIndex != draw.object) continue;
                const Box& box = boxes[k];
                bool apart = false; // the cheap test first
                for (int axis = 0; axis < 3; ++axis)
                    apart = apart || box[1][axis] < faceBounds[0][axis] || box[0][axis] > faceBounds[1][axis];
                if (apart || !shadowFaceMaySee(box, viewProj)) continue;
                if (bound != casterPipelines[group]) {
                    bound = casterPipelines[group];
                    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, bound);
                }
                const gpu::ShadowConstants constants{viewProj, item.objectIndex,
                                                     item.materialIndex, item.polyFlags, 0};
                vkCmdPushConstants(commands, pipelines->shadowLayout(),
                                   VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(constants),
                                   &constants);
                vkCmdDrawIndexed(commands, item.indexCount, 1, item.firstIndex, item.firstVertex, 0);
            }
        }
    }
    vkCmdEndRendering(commands);
    atlas.transition(commands, VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL);
}

/// UTA-0339: the movers' tiles, which only fragment shaders read.
void Renderer::Impl::recordSunShadowTiles(VkCommandBuffer commands, const SunShadowPlan& shadows,
                                          std::span<const gpu::Mat4> models) {
    std::vector<TileDraw> tiles;
    for (const SunShadowDraw& draw : shadows.draws)
        tiles.push_back({shadows.faces[draw.face].viewProj, draw.tile, draw.object});
    recordTiles(commands, sunShadowAtlas, tiles, models);
}

/// The lights' tiles: only those this frame's plan says to draw (SS 4.8).
void Renderer::Impl::recordShadowTiles(VkCommandBuffer commands, const ShadowPlan& shadows,
                                       std::span<const gpu::Mat4> models) {
    if (shadows.draws.empty()) return;
    std::vector<TileDraw> tiles;
    tiles.reserve(shadows.draws.size());
    for (const ShadowDraw& draw : shadows.draws)
        tiles.push_back({shadows.faces[draw.face].viewProj, draw.tile, gpu::NONE});
    recordTiles(commands, shadowAtlas, tiles, models);
    // The transition's scope ends at the fragment stage; the fog's scatter
    // pass samples the atlas from compute.
    memoryBarrier(commands, VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                  VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                  VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);

    // UTA-0333: each tile just drawn, copied into the haze's quarter-size
    // atlas, which the fog's scatter pass reads.
    if (enabled(Feature::VolumetricFog, tier)) {
        const std::array<VkDescriptorSet, 2> sets{slot().sceneSet, slot().fogSet};
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines->hazeShadow());
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines->fogLayout(), 0,
                                static_cast<std::uint32_t>(sets.size()), sets.data(), 0, nullptr);
        for (const ShadowDraw& draw : shadows.draws) {
            const gpu::ReduceConstants tile{draw.tile.x, draw.tile.y, draw.tile.size, 0};
            vkCmdPushConstants(commands, pipelines->fogLayout(), VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(tile), &tile);
            const std::uint32_t groups = (draw.tile.size / HAZE_SHADOW_STEP + 7) / 8; // local size 8 x 8
            vkCmdDispatch(commands, groups, groups, 1);
        }
        memoryBarrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
    }
}

/// 0. Clustered light culling, a compute pass (SS 4.6).
void Renderer::Impl::recordClusterCulling(VkCommandBuffer commands) {
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines->clusters());
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines->sceneLayout(), 0, 1, &slot().sceneSet, 0,
                            nullptr);
    vkCmdDispatch(commands, (gpu::CLUSTER_COUNT + 31) / 32, 1, 1); // cluster.comp's local size is 32
    // The culled lists are read by the fog's compute passes and the forward pass.
    memoryBarrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                  VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
}

/// 0.5. The fog volume (UTA-0015 SS 4.3): each froxel's light and extinction
/// from the lists just culled, then each column integrated front to back.
/// Both images stay in GENERAL, which the forward pass samples. The second
/// pipeline shares the layout, so the sets and the constants stay bound.
void Renderer::Impl::recordFogVolume(VkCommandBuffer commands, const gpu::FogConstants& fog) {
    // UTA-0299: a mirrored view leaves the volume and its history the player's.
    if (mirrorView || !enabled(Feature::VolumetricFog, tier)) return;
    const std::array<VkDescriptorSet, 2> fogSets{slot().sceneSet, slot().fogSet};
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines->fogScatter());
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines->fogLayout(), 0,
                            static_cast<std::uint32_t>(fogSets.size()), fogSets.data(), 0, nullptr);
    vkCmdPushConstants(commands, pipelines->fogLayout(), VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(fog), &fog);
    // fog_scatter.comp's local size is 4 x 4 x 4; fog_integrate.comp's 8 x 8.
    vkCmdDispatch(commands, (FOG_GRID[0] + 3) / 4, (FOG_GRID[1] + 3) / 4, (FOG_GRID[2] + 3) / 4);
    // Scattering is written above and read by the integration and the copy
    // below; the scatter's read of the history ends before the copy writes it.
    memoryBarrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_COPY_BIT,
                  VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines->fogIntegrate());
    vkCmdDispatch(commands, (FOG_GRID[0] + 7) / 8, (FOG_GRID[1] + 7) / 8, 1);
    // UTA-0356: this frame's scattering is the next frame's history. The
    // next scatter reads the copy, and writes scattering only after it is read.
    VkImageCopy copy{};
    copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.dstSubresource = copy.srcSubresource;
    copy.extent = {FOG_GRID[0], FOG_GRID[1], FOG_GRID[2]};
    vkCmdCopyImage(commands, fogScattering.handle(), VK_IMAGE_LAYOUT_GENERAL, fogHistory.handle(),
                   VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
    memoryBarrier(commands, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    // The integrated volume is sampled by the forward pass.
    memoryBarrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

/// The scene's targets made ready to draw into, each cleared by the first
/// pass that renders to it. The scene draws into the top-left region, and the
/// output stage upscales it over the whole target (UTA-0051 SS 4.4, UTA-0154).
SceneTargets Renderer::Impl::prepareSceneTargets(VkCommandBuffer commands, VkExtent2D region) {
    hdr.transition(commands, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    velocity.transition(commands, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    emission.transition(commands, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    depth.transition(commands, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);

    SceneTargets targets;
    targets.colours[0].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    targets.colours[0].imageView = hdr.view();
    targets.colours[0].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    targets.colours[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    targets.colours[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    targets.colours[1] = targets.colours[0];
    targets.colours[1].imageView = velocity.view();
    targets.colours[2] = targets.colours[0];
    targets.colours[2].imageView = emission.view(); // UTA-0053
    targets.depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    targets.depth.imageView = depth.view();
    targets.depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    targets.depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    targets.depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    targets.depth.clearValue.depthStencil = {1.0f, 0};
    targets.area = {{0, 0}, region};
    return targets;
}

/// UTA-0260: the opaque surfaces' depth first. Indoors several surfaces lie
/// behind most pixels, and the forward pass lit each one a nearer surface
/// later covered. With the depth drawn, it lights what is seen and no more.
/// The same vertex stage draws both, its position declared invariant, so a
/// surface meets its own depth exactly.
void Renderer::Impl::recordDepthPrePass(VkCommandBuffer commands, SceneTargets& targets, VkExtent2D region) {
    const VkRenderingInfo depthOnly = targets.rendering(0);
    vkCmdBeginRendering(commands, &depthOnly);
    recordBatches(commands, ScenePass::Depth, region);
    vkCmdEndRendering(commands);
    memoryBarrier(commands, VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                  VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                  VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    targets.depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
}

/// UTA-0054: contact.frag over the pre-pass's depth, at half the region's size.
void Renderer::Impl::recordContact(VkCommandBuffer commands, VkExtent2D region) {
    if (!drawsContact()) return;
    depth.transition(commands, VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL);
    contact.transition(commands, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    VkRenderingAttachmentInfo attachment{};
    attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    attachment.imageView = contact.view();
    attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    const VkExtent2D drawn{(region.width + 1) / 2, (region.height + 1) / 2};
    VkRenderingInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    pass.renderArea = {{0, 0}, drawn};
    pass.layerCount = 1;
    pass.colorAttachmentCount = 1;
    pass.pColorAttachments = &attachment;
    vkCmdBeginRendering(commands, &pass);
    setViewportTo(commands, drawn);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines->contact());
    const std::array sets = {slot().sceneSet, refractSet};
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines->sceneLayout(), 0,
                            static_cast<std::uint32_t>(sets.size()), sets.data(), 0, nullptr);
    vkCmdDraw(commands, 3, 1, 0, 0);
    vkCmdEndRendering(commands);
    contact.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    depth.transition(commands, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
}

/// UTA-0045: opaque shading still writes depth. Take a separate copy to
/// sample, adding the shapes here so they do not obscure the level's own passes.
void Renderer::Impl::recordScreenDepth(VkCommandBuffer commands, SceneTargets targets) {
    copySceneTarget(commands, depth, screenDepth, targets.area.extent);
    depth.transition(commands, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
    if (!shapeRuns.empty() && !shapeRuns.front().blended) {
        screenDepth.transition(commands, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
        targets.depth.imageView = screenDepth.view();
        const VkRenderingInfo rendering = targets.rendering(0);
        vkCmdBeginRendering(commands, &rendering);
        drawShapes(commands, targets.area.extent, true);
        vkCmdEndRendering(commands);
    }
    screenDepth.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

/// Every opaque, masked and sky batch, writing colour, velocity (zero while
/// Config::writesVelocity is off), emission and depth.
void Renderer::Impl::recordOpaque(VkCommandBuffer commands, const SceneTargets& targets, VkExtent2D region) {
    const VkRenderingInfo rendering = targets.rendering(3);
    vkCmdBeginRendering(commands, &rendering);
    recordBatches(commands, ScenePass::Opaque, region);
    vkCmdEndRendering(commands);
}

/// 1.5. UTA-0293 SS 4.4: the grass, after the opaque surfaces and before the
/// translucent ones. Opaque itself: it writes depth and all three targets, so
/// water and glass in front of it draw over it. One instanced draw a visible
/// cell, an instance a clump.
void Renderer::Impl::recordGrass(VkCommandBuffer commands, SceneTargets& targets, VkExtent2D region) {
    if (grassDraws.empty()) return;
    // The opaque pass's stores must reach this pass's loads and depth tests.
    memoryBarrier(commands,
                  VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT
                      | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                  VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT
                      | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                  VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT
                      | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT
                      | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    for (VkRenderingAttachmentInfo& colour : targets.colours) colour.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    targets.depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    const VkRenderingInfo rendering = targets.rendering(3);
    vkCmdBeginRendering(commands, &rendering);
    setViewportTo(commands, region);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines->sceneLayout(), 0, 1, &slot().sceneSet, 0,
                            nullptr);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines->grass());
    const GrassReach reach = grassReachOf(tier);
    for (const GrassDraw& draw : grassDraws) {
        const gpu::GrassConstants constants{draw.blades, reach.fadeStart, reach.end, 0};
        vkCmdPushConstants(commands, pipelines->sceneLayout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(constants), &constants);
        vkCmdDraw(commands, draw.blades * VERTICES_PER_BLADE, draw.instanceCount, 0, draw.firstInstance);
    }
    vkCmdEndRendering(commands);
}

/// 2. The translucent pass: colour only, depth-tested and not written.
void Renderer::Impl::recordTranslucent(VkCommandBuffer commands, SceneTargets& targets, VkExtent2D region) {
    // Rasterization order holds within one rendering instance, not across two:
    // the opaque pass's stores must reach this pass's loads and depth tests.
    memoryBarrier(commands,
                  VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT
                      | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                  VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT
                      | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                  VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT
                      | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT
                      | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    targets.colours[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    targets.depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    const VkRenderingInfo rendering = targets.rendering(1);
    vkCmdBeginRendering(commands, &rendering);
    // UTA-0054: first, so water and glass in front of a fence draw over its
    // edges too. A captured sky is a still picture, with no edge to shimmer.
    if (enabled(Feature::SoftCutouts, tier) && !skyCapturing) recordBatches(commands, ScenePass::CutoutEdge, region);
    recordBatches(commands, ScenePass::Translucent, region);
    vkCmdEndRendering(commands);
    recordRefraction(commands, targets, region);
}

/// UTA-0273 SS 4.2: whether `item` is refracting water this frame -- a Wet or
/// Wave liquid drawn translucent and not modulated, at a tier that refracts.
/// A sky window is left out: it draws the sky, not what lies behind it.
bool Renderer::Impl::refracts(const DrawItem& item) const {
    // UTA-0299: refraction turns depth into distance, which a mirrored view's is not.
    return !mirrorView && pipelines->refracts()
           && (item.polyFlags & (gpu::PF_TRANSLUCENT | gpu::PF_MODULATED | gpu::PF_FAKE_BACKDROP)) == gpu::PF_TRANSLUCENT
           && materials->isWater(item.materialIndex);
}

/// Whether `item` is refracting water drawn in this frame's Refract pass.
bool Renderer::Impl::refractsHere(const DrawItem& item) const {
    return refracts(item) && !skyCaptureLeavesOut(item, ScenePass::Refract);
}

/// UTA-0448: the part of the frame the refracting batches can read, from each
/// one's box where its object stands this frame.
PixelRect Renderer::Impl::refractionCopyOf(std::span<const gpu::Mat4> models, const ViewMatrices& matrices,
                                           const Camera& camera, VkExtent2D region) const {
    if (!enabled(Feature::WaterRefraction, tier)) return {};
    std::vector<Bounds> boxes;
    for (const DrawItem& item : geometry->draws)
        if (refractsHere(item)) boxes.push_back(worldBox(item.bounds, models[item.objectIndex]));
    return refractionReach(boxes, matrices.view, matrices.drawnProjection, region.width, region.height,
                           camera.nearPlane);
}

/// UTA-0273 SS 4.2 and SS 4.3: the translucent pass's second half. Only when a
/// refracting batch is on the frame, the part of hdr it can read is copied
/// (UTA-0448), and the refracting batches draw over it with the depth
/// attached read-only and sampled at once.
void Renderer::Impl::recordRefraction(VkCommandBuffer commands, SceneTargets& targets, VkExtent2D region) {
    // Empty also where every such batch is off the frame, so draws nothing.
    if (refractionCopy.empty()) return;

    hdr.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    sceneCopy.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageCopy copy{};
    copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.dstSubresource = copy.srcSubresource;
    const VkOffset3D corner{static_cast<std::int32_t>(refractionCopy.x), static_cast<std::int32_t>(refractionCopy.y),
                            0};
    copy.srcOffset = corner;
    copy.dstOffset = corner;
    copy.extent = {refractionCopy.width, refractionCopy.height, 1};
    vkCmdCopyImage(commands, hdr.handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, sceneCopy.handle(),
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    sceneCopy.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    hdr.transition(commands, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    depth.transition(commands, VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL);

    // Read-only, so it stores nothing: a STORE here writes the attachment at
    // the pass's end, which the transition below would then race.
    targets.depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL;
    targets.depth.storeOp = VK_ATTACHMENT_STORE_OP_NONE;
    const VkRenderingInfo rendering = targets.rendering(1);
    vkCmdBeginRendering(commands, &rendering);
    recordBatches(commands, ScenePass::Refract, region);
    vkCmdEndRendering(commands);

    // The flames' pass attaches the depth as every pass before this one did.
    depth.transition(commands, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
    targets.depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    targets.depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
}

/// 2.5. Camera-facing flames (UTA-0263 SS 4.4). Additive, so their order does
/// not matter and nothing is sorted. They write emission, which the
/// translucent pass binds no target for, so this pass binds all three;
/// velocity takes the flame's zero, added. UTA-0215: the water's specks are
/// drawn in the same pass, under water only. UTA-0321: so are the lights'
/// coronas, which add nothing to emission. UTA-0291: so are the flames' smoke
/// and sparks, and UTA-0280's bubbling liquids. Smoke hides, and is not sorted either: it is too thin for the
/// order of two flames' to show. A captured sky takes none, since it would hold
/// them still.
void Renderer::Impl::recordFlames(VkCommandBuffer commands, SceneTargets& targets, VkExtent2D region) {
    // UTA-0299: of these a mirror shows the flames alone; the embers read the
    // depth as distance, and the specks are the water about the real eye.
    const bool motes = !mirrorView && viewZone.water != 0 && enabled(Feature::WaterMotes, tier);
    const bool embers = flameCount != 0 && !skyCapturing && !mirrorView && enabled(Feature::Embers, tier);
    const bool reacts = !reactionDraws.empty();
    const bool readsDepth = coronaCount != 0 || embers || reacts;
    // UTA-0337: a layer's light holds that layer alone.
    if ((flameCount == 0 && !motes && !readsDepth) || (skyCapturing && skyLayerCapture != 0)) return;
    memoryBarrier(commands,
                  VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT
                      | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                  VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT
                      | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                  VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT
                      | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT
                      | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    // Every attachment keeps what the passes before drew.
    for (VkRenderingAttachmentInfo& colour : targets.colours) colour.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    targets.depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    if (readsDepth) {
        // UTA-0511: the coronas, UTA-0291's embers and UTA-0280's reactions sample the
        // depth, so it is attached read-only, as the refracting water's pass
        // attaches it. Nothing here writes it.
        depth.transition(commands, VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL);
        targets.depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL;
        targets.depth.storeOp = VK_ATTACHMENT_STORE_OP_NONE;
    }
    const VkRenderingInfo rendering = targets.rendering(3);
    vkCmdBeginRendering(commands, &rendering);
    setViewportTo(commands, region);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines->sceneLayout(), 0, 1, &slot().sceneSet, 0,
                            nullptr);
    if (flameCount != 0) {
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines->flame());
        vkCmdDraw(commands, 6, flameCount, 0, 0); // flame.vert's six corners, one instance a flame
    }
    if (readsDepth)
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines->sceneLayout(), 1, 1, &refractSet,
                                0, nullptr);
    if (embers) {
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines->ember());
        vkCmdDraw(commands, gpu::EMBER_VERTICES, flameCount, 0, 0); // one instance a flame, as flame.vert's
    }
    if (reacts) {
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines->reaction());
        const VkBuffer points = reactionPoints.handle();
        const VkDeviceSize start = 0;
        vkCmdBindVertexBuffers(commands, 0, 1, &points, &start);
        for (const std::uint32_t cell : reactionDraws)
            vkCmdDraw(commands, gpu::REACTION_VERTICES, reactionCells[cell].count, 0, reactionCells[cell].first);
    }
    if (motes) {
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines->mote());
        vkCmdDraw(commands, 6, MOTE_COUNT, 0, 0); // mote.vert's six corners, one instance a speck
    }
    if (coronaCount != 0) {
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines->corona());
        const VkBuffer instances = slot().coronas.handle();
        const VkDeviceSize start = 0;
        vkCmdBindVertexBuffers(commands, 0, 1, &instances, &start);
        vkCmdDraw(commands, 6, coronaCount, 0, 0); // corona.vert's six corners, one instance a light
    }
    vkCmdEndRendering(commands);
    if (readsDepth) { // the shapes after this pass write the depth
        depth.transition(commands, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
        targets.depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        targets.depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    }
}

/// 2.75. UTA-0019 SS 4.8's stand-in shapes, over everything the level draws
/// and before the bloom, in the Flames step's time. A frame with none begins
/// no pass. Into colour alone, depth-tested against the level's: the velocity
/// target keeps what lies behind a shape, which tracks no motion of its own,
/// and the emission target gets nothing, so a shape does not glow. They are
/// unlit and unfogged; placeShapes undid the exposure, so the output stage
/// shows each as its colour, through the same tone map and upscale as the level.
void Renderer::Impl::recordShapes(VkCommandBuffer commands, SceneTargets& targets, VkExtent2D region) {
    if (shapeRuns.empty() || skyCapturing) return;
    memoryBarrier(commands,
                  VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT
                      | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                  VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT
                      | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                  VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT
                      | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT
                      | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    targets.colours[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    targets.depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    const VkRenderingInfo rendering = targets.rendering(1);
    vkCmdBeginRendering(commands, &rendering);
    drawShapes(commands, region, false);
    vkCmdEndRendering(commands);
}

void Renderer::Impl::drawShapes(VkCommandBuffer commands, VkExtent2D region, bool depthOnly) {
    setViewportTo(commands, region);
    vkCmdPushConstants(commands, pipelines->shapeLayout(), VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(shapeConstants),
                       &shapeConstants);
    const VkBuffer instances = slot().shapeInstances.handle();
    const VkDeviceSize start = 0;
    vkCmdBindVertexBuffers(commands, 0, 1, &instances, &start);
    std::optional<bool> bound;
    for (const ShapeRun& run : shapeRuns) {
        if (depthOnly && run.blended) break;
        if (bound != run.blended) {
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS,
                              depthOnly ? pipelines->shapeDepth() : pipelines->shape(run.blended));
            bound = run.blended;
        }
        vkCmdDraw(commands, gpu::SHAPE_VERTICES[run.kind], run.count, 0, run.first);
    }
}

/// 2.75. UTA-0470's explosions, after the shapes so one is not painted over by
/// a dummy behind it, whose depth hides what it should. They read the depth to
/// fade where they meet the level, so it is attached read-only, as the coronas'
/// pass attaches it. A frame with none begins no pass.
void Renderer::Impl::recordBlasts(VkCommandBuffer commands, SceneTargets& targets, VkExtent2D region) {
    if (blastCount == 0 || skyCapturing) return;
    memoryBarrier(commands, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                  VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    for (VkRenderingAttachmentInfo& colour : targets.colours) colour.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    depth.transition(commands, VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL);
    targets.depth.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    targets.depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL;
    targets.depth.storeOp = VK_ATTACHMENT_STORE_OP_NONE;
    const VkRenderingInfo rendering = targets.rendering(3);
    vkCmdBeginRendering(commands, &rendering);
    setViewportTo(commands, region);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines->blast());
    const std::array sets = {slot().sceneSet, refractSet};
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines->sceneLayout(), 0,
                            static_cast<std::uint32_t>(sets.size()), sets.data(), 0, nullptr);
    const VkBuffer instances = slot().blastInstances.handle();
    const VkDeviceSize start = 0;
    vkCmdBindVertexBuffers(commands, 0, 1, &instances, &start);
    vkCmdDraw(commands, gpu::BLAST_VERTICES, blastCount, 0, 0);
    vkCmdEndRendering(commands);
    depth.transition(commands, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL);
    targets.depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    targets.depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
}

/// UTA-0337: while UTA-0163 captures the sky, which batches it leaves out.
/// The sky's faces (skyLayerCapture 0) are captured without the sky zone's
/// layers. A layer's light (skyLayerCapture i + 1, for layer i) colours that
/// layer alone, while everything still draws its depth, so solid things
/// still hide it. Object 0 is the level, and the layers are its batches
/// (Geometry.h's DrawItem).
bool Renderer::Impl::skyCaptureLeavesOut(const DrawItem& item, ScenePass pass) const {
    if (!skyCapturing) return false;
    const bool level = item.objectIndex == 0;
    const auto layerOf = [&](const SkyLayer& layer) { return item.firstIndex == layer.firstIndex; };
    if (skyLayerCapture == 0) return level && std::ranges::any_of(skyLayers.layers, layerOf);
    if (pass == ScenePass::Depth) return false;
    return !level || !layerOf(skyLayers.layers[skyLayerCapture - 1]);
}

/// The batches `pass` draws, inside a rendering instance the caller began.
void Renderer::Impl::recordBatches(VkCommandBuffer commands, ScenePass pass, VkExtent2D region) {
    setViewportTo(commands, region);
    if (geometry->draws.empty()) return;
    // The vertices, then their SurfaceVertex stream.
    const std::array<VkBuffer, 2> vertexBuffers = {geometry->vertices.handle(), geometry->surfaceVertices.handle()};
    const std::array<VkDeviceSize, 2> zeros = {0, 0};
    vkCmdBindVertexBuffers(commands, 0, 2, vertexBuffers.data(), zeros.data());
    vkCmdBindIndexBuffer(commands, geometry->indices.handle(), 0, VK_INDEX_TYPE_UINT32);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines->sceneLayout(), 0, 1, &slot().sceneSet, 0,
                            nullptr);
    if (pass == ScenePass::Refract)
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines->sceneLayout(), 1, 1, &refractSet,
                                0, nullptr);
    // UTA-0269: the pan in double, then its fraction, so a float never
    // holds rate * seconds, which loses the fraction within the hour.
    // UTA-0276: times the camera's zone's speed on that axis.
    const auto panned = [this](float rate, std::size_t axis) {
        // A pan that is not finite reads as none (review-code 2026-10-15).
        const double pan =
            std::fmod(static_cast<double>(rate) * static_cast<double>(cameraPanSpeed[axis]) * lastLightSeconds, 1.0);
        return std::isfinite(pan) ? static_cast<float>(pan) : 0.0F;
    };
    for (const DrawItem& item : geometry->draws) {
        if (skyCaptureLeavesOut(item, pass)) continue;
        // UTA-0299: the mirror this frame shows is opaque, its reflection what
        // lies behind its picture (scene.frag).
        const bool showsMirror = !mirrorView && mirrorShown && item.mirror == *mirrorShown;
        const std::uint32_t drawnFlags = showsMirror ? item.polyFlags & ~gpu::PF_TRANSLUCENT : item.polyFlags;
        // UTA-0271: a modulated surface blends too, so it is drawn with them.
        const bool blended = (drawnFlags & (gpu::PF_TRANSLUCENT | gpu::PF_MODULATED)) != 0;
        const bool blendedPass = pass == ScenePass::Translucent || pass == ScenePass::Refract;
        if (blended != blendedPass) continue;
        // UTA-0273 SS 4.2: refracting water draws in the second half alone.
        if (blendedPass && refracts(item) != (pass == ScenePass::Refract)) continue;
        constexpr std::uint32_t NOT_CUT_OUT = gpu::PF_TRANSLUCENT | gpu::PF_MODULATED | gpu::PF_FAKE_BACKDROP;
        if (pass == ScenePass::CutoutEdge && (item.polyFlags & (gpu::PF_MASKED | NOT_CUT_OUT)) != gpu::PF_MASKED) continue;
        // A masked surface's holes are its shader's to cut, so its depth is
        // not drawn ahead; it is tested and written in the forward pass.
        if (pass == ScenePass::Depth && (item.polyFlags & gpu::PF_MASKED) != 0) continue;
        const bool glossy = materials->isGlossy(item.materialIndex);
        const VkPipeline pipeline = pass == ScenePass::Depth        ? pipelines->depthFor(drawnFlags)
                                    : pass == ScenePass::Refract    ? pipelines->refractFor(item.polyFlags)
                                    : pass == ScenePass::CutoutEdge ? pipelines->cutoutEdgeFor(drawnFlags, glossy)
                                                                    : pipelines->sceneFor(drawnFlags, glossy);
        // UTA-0722: one that could not be made on demand; drawView reports it.
        if (pipeline == VK_NULL_HANDLE) continue;
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        // A mirrored mover winds the other way on screen, so its front face is the other one.
        // So does everything in UTA-0299's mirrored view.
        const VkFrontFace front = mirrored[item.objectIndex] != mirrorView ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
        vkCmdSetFrontFace(commands, front);
        // UTA-0311: UT99 adds a mover's polygons to the level's BSP after the
        // level's own, so a coplanar level surface is drawn and the mover's is
        // not. Pushing a mover's depth back by about a step of the depth
        // buffer, plus one pixel's slope, makes the level win that tie here.
        // Both passes set the same bias, so a mover still meets its own depth.
        const bool mover = item.objectIndex != 0;
        vkCmdSetDepthBias(commands, mover ? 2.0f : 0.0f, 0.0f, mover ? 1.0f : 0.0f);
        const gpu::DrawConstants constants{item.objectIndex, item.materialIndex, item.polyFlags, showsMirror ? 1u : 0u,
                                           {panned(item.panRate[0], 0), panned(item.panRate[1], 1)}};
        vkCmdPushConstants(commands, pipelines->sceneLayout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(constants), &constants);
        // UTA-0299: whether anything hides this part of a mirror.
        const bool asks = pass != ScenePass::Depth && pass != ScenePass::CutoutEdge && !mirrorView && !skyCapturing
                          && item.mirrorQuery < MIRROR_QUERIES && mirrorImage.view() != VK_NULL_HANDLE;
        if (asks) {
            mirrorsAsked |= std::uint64_t{1} << item.mirrorQuery;
            vkCmdBeginQuery(commands, mirrorQueries, slotIndex * MIRROR_QUERIES + item.mirrorQuery, 0);
        }
        vkCmdDrawIndexed(commands, item.indexCount, 1, item.firstIndex, item.firstVertex, 0);
        if (asks) vkCmdEndQuery(commands, mirrorQueries, slotIndex * MIRROR_QUERIES + item.mirrorQuery);
    }
}

/// 3. Emissive bloom (UTA-0053): down the chain from the emission target,
/// then back up it, each upsample added into the level above. Every read is
/// clamped to the part of its source the region drew (UTA-0051 SS 4.4).
void Renderer::Impl::recordBloom(VkCommandBuffer commands, VkExtent2D region) {
    if (!enabled(Feature::Bloom, tier)) {
        // post.frag reads nothing from it at strength 0, but its set still names it.
        bloom[0].transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        return;
    }
    const std::array<float, 2> drawnShare{static_cast<float>(region.width) / static_cast<float>(config.width),
                                          static_cast<float>(region.height) / static_cast<float>(config.height)};
    emission.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    recordBloomLevel(commands, bloom[0], pipelines->bloomDownsample(), emissionSet, emission,
                     gpu::BLOOM_DOWNSAMPLE_FIRST, drawnShare);
    for (std::size_t k = 1; k < BLOOM_LEVELS; ++k)
        recordBloomLevel(commands, bloom[k], pipelines->bloomDownsample(), bloomSets[k - 1], bloom[k - 1],
                         gpu::BLOOM_DOWNSAMPLE, drawnShare);
    for (std::size_t k = BLOOM_LEVELS - 1; k > 0; --k)
        recordBloomLevel(commands, bloom[k - 1], pipelines->bloomUpsample(), bloomSets[k], bloom[k],
                         gpu::BLOOM_UPSAMPLE, drawnShare);
}

/// One step of the bloom chain: `source` filtered into `target` by `mode`.
/// `drawnShare` is the share of the target's width and height the region drew.
void Renderer::Impl::recordBloomLevel(VkCommandBuffer commands, Image& target, VkPipeline pipeline,
                                      VkDescriptorSet sourceSet, const Image& source, std::uint32_t mode,
                                      std::array<float, 2> drawnShare) {
    const ImageDesc& to = target.desc();
    const ImageDesc& from = source.desc();
    target.transition(commands, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    VkRenderingAttachmentInfo attachment{};
    attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    attachment.imageView = target.view();
    attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    // An upsample adds into what that level's downsample left there.
    attachment.loadOp = mode == gpu::BLOOM_UPSAMPLE ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    pass.renderArea = {{0, 0}, {to.width, to.height}};
    pass.layerCount = 1;
    pass.colorAttachmentCount = 1;
    pass.pColorAttachments = &attachment;
    vkCmdBeginRendering(commands, &pass);
    setViewportTo(commands, {to.width, to.height});
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines->bloomLayout(), 0, 1, &sourceSet, 0,
                            nullptr);
    const auto sourceWidth = static_cast<float>(from.width), sourceHeight = static_cast<float>(from.height);
    const gpu::BloomConstants constants{
        {1.0f / sourceWidth, 1.0f / sourceHeight},
        {1.0f / static_cast<float>(to.width), 1.0f / static_cast<float>(to.height)},
        {std::max(0.0f, drawnShare[0] - 0.5f / sourceWidth), std::max(0.0f, drawnShare[1] - 0.5f / sourceHeight)},
        BLOOM_RADIUS,
        mode};
    vkCmdPushConstants(commands, pipelines->bloomLayout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(constants),
                       &constants);
    vkCmdDraw(commands, 3, 1, 0, 0);
    vkCmdEndRendering(commands);
    target.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

/// 3.5. UTA-0300: the drawn region shrunk to the meter's size, whose texels
/// each average four of its own, and copied where the host reads it.
void Renderer::Impl::recordMeter(VkCommandBuffer commands, VkExtent2D region) {
    if (!adapts()) return;
    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[1] = {static_cast<std::int32_t>(region.width), static_cast<std::int32_t>(region.height), 1};
    blit.dstSubresource = blit.srcSubresource;
    blit.dstOffsets[1] = {static_cast<std::int32_t>(METER_WIDTH), static_cast<std::int32_t>(METER_HEIGHT), 1};
    hdr.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    meterImage.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vkCmdBlitImage(commands, hdr.handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, meterImage.handle(),
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
    meterImage.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy copy{};
    copy.imageSubresource = blit.srcSubresource;
    copy.imageExtent = {METER_WIDTH, METER_HEIGHT, 1};
    vkCmdCopyImageToBuffer(commands, meterImage.handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, slot().meter.handle(),
                           1, &copy);
    memoryBarrier(commands, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_HOST_BIT,
                  VK_ACCESS_2_HOST_READ_BIT);
}

/// 4. The output stage: the bloom added, then exposure and the tone map. A
/// frame drawn at full size is tone mapped straight into `output`. A smaller
/// region is tone mapped into FSR 1's input, which EASU upscales and RCAS
/// sharpens into `output` (UTA-0154). An anti-aliased frame is tone mapped
/// into FSR 1's input either way, and FXAA reads it: into `output` at full
/// size, and otherwise into the copy EASU reads (UTA-0053). A frame under
/// linearOutput skips FXAA, as UTA-0051 SS 4.4 says.
void Renderer::Impl::recordOutput(VkCommandBuffer commands, VkExtent2D region) {
    hdr.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    const bool fullSize = region.width == config.width && region.height == config.height;
    const bool fxaa = antiAliasing && !config.linearOutput;
    if (fullSize && !fxaa) {
        recordFullTargetPass(commands, output, pipelines->post(), postSet, false, region);
        return;
    }
    // Only the region and the texels past it that EASU's taps reach; the rest
    // of the target is never read. FXAA reads no further.
    const VkExtent2D read{std::min(region.width + EASU_REACH, config.width),
                          std::min(region.height + EASU_REACH, config.height)};
    // Where FXAA's images exist but it is skipped, EASU's set still reads
    // FXAA's copy, so the input is written there instead.
    Image& input = antiAliasing && !fxaa ? antialiased : upscaleInput;
    recordFullTargetPass(commands, input, pipelines->upscaleInput(), postSet, true, region, read);
    input.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (fullSize) {
        recordFullTargetPass(commands, output, pipelines->fxaa(false), fxaaSet, false, region);
        return;
    }
    if (fxaa) {
        recordFullTargetPass(commands, antialiased, pipelines->fxaa(true), fxaaSet, true, region, read);
        antialiased.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    recordFullTargetPass(commands, upscaled, pipelines->easu(), easuSet, false, region);
    upscaled.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    recordFullTargetPass(commands, output, pipelines->rcas(), rcasSet, false, region);
}

/// One of the output stage's passes, drawn over `area` of `target`, or the
/// whole of it.
void Renderer::Impl::recordFullTargetPass(VkCommandBuffer commands, Image& target, VkPipeline pipeline,
                                          VkDescriptorSet set, bool writesFsrInput, VkExtent2D region,
                                          VkExtent2D area) {
    const VkExtent2D extent{config.width, config.height};
    const VkExtent2D drawn = area.width == 0 || area.height == 0 ? extent : area;
    target.transition(commands, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    VkRenderingAttachmentInfo attachment{};
    attachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    attachment.imageView = target.view();
    attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo pass{};
    pass.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    pass.renderArea = {{0, 0}, drawn};
    pass.layerCount = 1;
    pass.colorAttachmentCount = 1;
    pass.pColorAttachments = &attachment;
    vkCmdBeginRendering(commands, &pass);
    setViewportTo(commands, extent);
    const VkRect2D scissor{{0, 0}, drawn};
    vkCmdSetScissor(commands, 0, 1, &scissor);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines->postLayout(), 0, 1, &set, 0, nullptr);
    const bool bloomOn = enabled(Feature::Bloom, tier);
    // UTA-0300: the whole picture's exposure moves, the shapes and water that
    // undid EXPOSURE with it.
    const float exposure = adapts() ? static_cast<float>(EXPOSURE * eye.exposureScale()) : EXPOSURE;
    const gpu::PostConstants constants{exposure, config.linearOutput ? 1u : 0u, {region.width, region.height},
                                       writesFsrInput ? 1u : 0u,
                                       // UTA-0292: the emission target holds light terms, not glow.
                                       bloomOn && !config.lightTerms ? BLOOM_STRENGTH : 0.0f,
                                       0.0f, // reserved; UTA-0215 SS 4.4's clock follows
                                       std::isfinite(lastLightSeconds)
                                           ? static_cast<float>(std::fmod(lastLightSeconds, FLAME_CLOCK_WRAP))
                                           : 0.0f,
                                       viewZone.water != 0
                                           ? std::array<float, 4>{viewZone.viewFog[0], viewZone.viewFog[1],
                                                                  viewZone.viewFog[2], 1.0f}
                                           : std::array<float, 4>{},
                                       grade};
    vkCmdPushConstants(commands, pipelines->postLayout(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(constants),
                       &constants);
    vkCmdDraw(commands, 3, 1, 0, 0);
    vkCmdEndRendering(commands);
}

// -- Renderer ------------------------------------------------------------------

Renderer::Renderer(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Renderer::Renderer(Renderer&&) noexcept = default;
Renderer& Renderer::operator=(Renderer&&) noexcept = default;
Renderer::~Renderer() = default;

Result<Renderer> Renderer::create(const Config& config) {
    if (config.width == 0 || config.height == 0)
        return fail(ErrorCode::InvalidArgument,
                    std::format("a {}x{} target has no pixels to draw", config.width, config.height));
    // SS 4.3: createSurface selects the path, and the extensions must agree.
    const bool extensions = !config.instanceExtensions.empty();
    const bool presenting = static_cast<bool>(config.createSurface);
    if (extensions != presenting)
        return fail(ErrorCode::InvalidArgument,
                    extensions ? "instanceExtensions names a window's extensions but createSurface is unset"
                               : "createSurface is set but instanceExtensions names none");
    if (!std::isfinite(config.hazeScale) || config.hazeScale < 0)
        return fail(ErrorCode::InvalidArgument,
                    std::format("a hazeScale of {} is not a finite value of at least 0 (UTA-0015 SS 4.5)",
                                config.hazeScale));
    if (config.framesInFlight < 1 || config.framesInFlight > FRAMES_IN_FLIGHT)
        return fail(ErrorCode::InvalidArgument,
                    std::format("{} frames in flight: 1 or {} may be (UTA-0653)", config.framesInFlight,
                                FRAMES_IN_FLIGHT));
    auto impl = std::make_unique<Impl>();
    impl->config = config;
    UTA_TRY(impl->gpu,
            Gpu::create(config.validation, config.instanceExtensions, config.createSurface, config.shaderStatistics,
                        config.halfPrecisionUpscale));
    impl->gpu->failOnValidationError(config.failOnValidationError);
    // UTA-0051 SS 4.3: once, from the chosen device, unless the caller named one.
    impl->tier = config.tier.value_or(defaultTier(impl->gpu->type(), impl->gpu->deviceLocalBytes()));
    if (config.tier) {
        UTA_LOG(logRender, LogLevel::Info, "quality tier: {}, given", tierName(impl->tier));
    } else {
        UTA_LOG(logRender, LogLevel::Info, "quality tier: {}, chosen from the device ({} MiB device-local)",
                tierName(impl->tier), impl->gpu->deviceLocalBytes() / (1024u * 1024u));
    }
    UTA_TRY(impl->pipelines,
            Pipelines::create(*impl->gpu, {HDR_FORMAT, VELOCITY_FORMAT, DEPTH_FORMAT, OUTPUT_FORMAT, HDR_FORMAT, DISPLAY_FORMAT, CONTACT_FORMAT},
                              impl->tier, config.lightTerms, config.specular, config.writesVelocity,
                              config.pipelinesOnDemand));
    if (presenting) {
        UTA_TRY(impl->swapchain, Swapchain::create(*impl->gpu, config.width, config.height));
        impl->adoptSwapchainExtent();
    }
    impl->antiAliasing = enabled(Feature::AntiAliasing, impl->tier) && !config.linearOutput && !config.lightTerms;
    UTA_CHECK(impl->createTargets());
    impl->shadowPlanner = ShadowPlanner(shadowDetailOf(impl->tier));
    UTA_CHECK(impl->createShadowAtlas());
    UTA_CHECK(impl->createSamplers());
    UTA_CHECK(impl->createStandIns());
    UTA_CHECK(impl->createFogVolumes());
    UTA_CHECK(impl->createPassTimes());
    UTA_CHECK(impl->createSlots());
    // UTA-0653 SS 4.4: with no timestamps the frame's time is the wall time of
    // its submit and wait, so one frame is in flight.
    impl->framesInFlight = impl->passTimes != VK_NULL_HANDLE ? config.framesInFlight : 1;
    return Renderer(std::move(impl));
}

Result<void> Renderer::draw(const ubundle::Bundle& bundle, const Camera& camera) {
    Impl& impl = *impl_;
    // SS 4.3: the swapchain is rebuilt after a resize, when acquire or present
    // said it no longer matches its surface, and while the window is minimised
    // -- so it notices the window coming back.
    impl.lastDrawSkipped = true; // until a frame is drawn below
    if (impl.swapchain && (impl.resized || impl.swapchain->stale() || impl.swapchain->empty())) {
        // UTA-0653 SS 4.3: no frame may still wait on the old one's semaphores.
        UTA_CHECK(impl.finishAll());
        // A create that fails once handed `old` still retires it, and a retired swapchain may not
        // be passed as `old` again, so the next attempt passes none.
        VkSwapchainKHR old = impl.swapchainRetired ? VK_NULL_HANDLE : impl.swapchain->handle();
        Result<std::unique_ptr<Swapchain>> rebuilt =
            Swapchain::create(*impl.gpu, impl.config.width, impl.config.height, &old);
        if (!rebuilt) {
            impl.swapchainRetired = old == VK_NULL_HANDLE;
            return std::unexpected(rebuilt.error());
        }
        impl.swapchainRetired = false;
        impl.swapchain = std::move(*rebuilt);
        if (impl.adoptSwapchainExtent()) impl.resized = true;
    }
    if (impl.swapchain && impl.swapchain->empty()) return {}; // a minimised window draws nothing

    // SS 4.3: a resize takes effect here -- every size-bound target, and the
    // output stage's view of the colour one.
    if (impl.resized) {
        UTA_CHECK(impl.finishAll()); // UTA-0653 SS 4.4: the frames in flight draw into the old ones
        UTA_CHECK(impl.createTargets());
        UTA_CHECK(impl.createMirrorImage());
        // A level whose upload failed has no shape, and is uploaded again below.
        if (!(impl.shape == BundleShape{})) UTA_CHECK(impl.writeDescriptors());
        impl.resized = false;
    }
    const auto checkStarted = std::chrono::steady_clock::now();
    if (const BundleShape shape = shapeOf(bundle); !(shape == impl.shape) || !impl.geometry) {
        impl.shape = BundleShape{};
        UTA_CHECK(impl.finishAll()); // UTA-0653 SS 4.4: upload replaces what the frames in flight read
        UTA_CHECK(impl.upload(bundle));
        impl.shape = shape;
        impl.fogFrames = 0; // UTA-0356: another level's fog is no history for this one
        impl.previousProjection.reset();
    }
    impl.bundleCheck = std::chrono::steady_clock::now() - checkStarted;

    // UTA-0163: a new level's sky, drawn once, before its first frame. Nothing
    // is presented; the faces go into the sky texture.
    if (impl.skyPending) {
        // UTA-0337: then each layer's light, into its own six faces.
        impl.skyCapturing = true;
        for (std::uint32_t capture = 0; capture <= impl.skyLayers.layers.size(); ++capture) {
            impl.skyLayerCapture = capture;
            for (std::uint32_t face = 0; face < 6; ++face) {
                const Camera faceCamera = skyFaceCamera(*impl.skyView, face, impl.config.width, impl.config.height);
                Result<void> drawn = impl.beginSlot();
                if (drawn) drawn = impl.drawView(bundle, faceCamera, std::nullopt, face);
                if (!drawn) {
                    impl.skyCapturing = false;
                    impl.skyLayerCapture = 0;
                }
                UTA_CHECK(drawn);
            }
        }
        impl.skyCapturing = false;
        impl.skyLayerCapture = 0;
        // Cleared once every face is in, so a failed face is drawn again.
        impl.skyPending = false;
        impl.skyReady = true;
        impl.previousViewProj.reset(); // the faces' views are not the player's last
        impl.previousFlameSeconds.reset();
        impl.fogFrames = 0;            // UTA-0356: nor is their fog the history
    }

    if (impl.roomsPending) UTA_CHECK(impl.captureRooms(bundle));

    // UTA-0299: the room as the mirror in view shows it, before the frame that
    // samples it. It leaves what the next frame takes from this one alone, so a
    // skip below still changes nothing.
    impl.mirrorShown.reset();
    if (const std::optional<std::uint32_t> mirror = impl.chooseMirror(camera)) {
        UTA_CHECK(impl.beginSlot());
        impl.mirrorView = true;
        const Result<void> reflection = impl.drawView(bundle, camera, std::nullopt, std::nullopt, mirror);
        impl.mirrorView = false;
        UTA_CHECK(reflection);
        impl.mirrorShown = mirror;
    }

    // Before anything is planned: a skipped frame must change nothing (Swapchain.h).
    UTA_CHECK(impl.beginSlot());
    std::optional<std::uint32_t> image;
    if (impl.swapchain) {
        UTA_TRY(image, impl.swapchain->acquire(impl.slot().acquired));
        if (!image) return {}; // out of date: rebuilt at the top of the next frame
    }

    Result<void> drawn = impl.drawView(bundle, camera, image, std::nullopt);
    if (!drawn && image) {
        impl.swapchain->markStale();
        UTA_CHECK(impl.renewAcquired());
    }
    if (drawn) impl.lastDrawSkipped = false;
    return drawn;
}

Result<void> Renderer::Impl::drawView(const ubundle::Bundle& bundle, const Camera& camera,
                                      std::optional<std::uint32_t> image, std::optional<std::uint32_t> skyFace,
                                      std::optional<std::uint32_t> mirror, std::optional<std::uint32_t> roomFace) {
    // UTA-0653 INV-2: every write below goes to this slot, so its last frame
    // must be finished (beginSlot).
    if (slot().pending) return fail(ErrorCode::InvalidArgument, "a frame slot was written while its frame was pending");
    FrameTimes times;
    times.viewStarted = std::chrono::steady_clock::now();
    // UTA-0051 SS 4.4: the scale this frame draws at, and the top-left region of
    // the targets it covers.
    const TierSettings settings = settingsOf(tier);
    // UTA-0301: a room's face is drawn at twice its picture's side, so the copy
    // halves it, and never past the target's.
    const double scale =
        roomFace ? std::min(2.0 * ROOM_FACE_SIZE / std::min(config.width, config.height), 1.0)
                 : scaleFor(skyFace.has_value(), settings) * (mirror ? mirrorScaleOf(tier) : 1.0);
    if (enabled(Feature::ColourGrading, tier) && !config.linearOutput && !config.lightTerms) {
        const ubundle::Grade look = bundle.grade.value_or(SHARED_GRADE);
        grade = {look.contrast, look.saturation, look.warmth, 1.0f};
    } else {
        grade = {};
    }
    const auto regionOf = [scale](std::uint32_t full) {
        const auto scaled = static_cast<std::uint32_t>(std::ceil(scale * full));
        return std::clamp<std::uint32_t>(scaled, 1, full);
    };
    const VkExtent2D region{regionOf(config.width), regionOf(config.height)};

    // SS 4.3: the projection is this library's, and the previous frame's view
    // is cached here rather than supplied -- so a camera that did not move
    // produces zero motion. It, the jitter and the cluster grid take the region.
    // UTA-0299: a mirrored view is the camera's of the world reflected, which
    // is seen from the eye's own reflection. The zone the eye is in stays its own.
    const MirrorPlane* const plane = mirror ? &geometry->mirrors[*mirror] : nullptr;
    Camera seenFrom = camera;
    if (plane != nullptr) seenFrom.location = reflected(*plane, camera.location);
    const bool aside = skyFace || mirror || roomFace; // not the player's own view
    const gpu::Mat4 view = plane != nullptr ? multiply(viewOf(camera), reflectionOf(*plane)) : viewOf(camera);
    const gpu::Mat4 straight = projectionOf(camera, region.width, region.height);
    const gpu::Mat4 projection = plane != nullptr ? clippedAt(straight, view, *plane) : straight;
    const ViewMatrices matrices{
        view, multiply(projection, view),
        jitter && !mirror && !roomFace ? jittered(projection, haltonJitter(frameIndex), region.width, region.height) : projection};

    const double seconds = pinnedLightSeconds
                               ? *pinnedLightSeconds
                               : std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    lastLightSeconds = seconds;
    // UTA-0286 SS 4.4: the fire looks run on the same clock.
    materials->advanceFires(seconds, pinnedLightSeconds.has_value(), slotIndex);
    std::vector<gpu::Light> frameLights = drawnLights(bundle, seconds);

    gpu::FrameData frame = frameDataOf(bundle, seenFrom, region, matrices, seconds, skyFace.has_value());
    // UTA-0438 SS 4.3: drawnLights put the special-lit lights last.
    frame.specialCount = specialLightCount(bundle);
    frame.specialFirst = static_cast<std::uint32_t>(frameLights.size()) - frame.specialCount;
    std::vector<gpu::Mat4> models = placeObjects(bundle);
    refractionCopy = refractionCopyOf(models, matrices, camera, region);
    // UTA-0718: the planners count a tile as drawn once planned, so a frame
    // that is never submitted makes them forget.
    struct Unsent {
        Impl* impl;
        ~Unsent() {
            if (impl == nullptr) return;
            impl->shadowPlanner.reset();
            impl->sunShadowPlanner.forgetTiles();
        }
    } unsent{this};
    const ShadowPlan plan = planShadows(bundle, models);
    // UTA-0339: the sky room takes its sun whole, unshadowed.
    const SunShadowPlan sunShadows =
        skyFace ? SunShadowPlan{} : planSunShadows(bundle, models, matrices.viewProj, seenFrom);
    placeLights(frame, frameLights, plan, camera);
    const std::uint8_t cameraZone = placeViewZone(frame, bundle, camera);
    placeSkyLayers(frame, bundle, camera, region, skyFace.has_value());
    placeOpenSea(frame, bundle, skyFace.has_value(), mirrorView);
    const FogSetup fog = fogSetupOf(bundle, camera, region, frameLights, cameraZone, skyFace || roomFace);
    UTA_CHECK(uploadFrame(frame, frameLights, plan, sunShadows));
    UTA_CHECK(placeShapes(frame, camera, region, aside));
    UTA_CHECK(placeCoronas(bundle, camera, seconds, aside));
    UTA_CHECK(placeBlasts(bundle, camera, aside));
    // UTA-0293 SS 4.4: the cells this view sees. A face of the sky draws none,
    // nor does a mirror.
    grassDraws = aside ? std::vector<GrassDraw>{} : visibleGrass(grassRuns, matrices.viewProj, camera.location, tier);
    reactionDraws = aside ? std::vector<std::uint32_t>{}
                            : visibleReactions(reactionCells, matrices.viewProj, camera.location);

    // UTA-0452: the overlay goes on the presented image only.
    OverlayLayout overlay;
    if (image) {
        overlay = layOutOverlay(overlayText, swapchain->extent().width, swapchain->extent().height, crosshair,
                                overlayLabels, crosshairUp);
        if (!overlay.empty()) UTA_CHECK(holdOverlayPixels(overlay.pixelCount()));
    }

    // UTA-0653: submitted, not waited for; the slot's next use waits. The
    // frame's time is read when it finishes (finishSlot).
    times.started = std::chrono::steady_clock::now();
    times.waiting = slotWait;
    FrameSlot& frameSlot = slot();
    const Result<void> ran = gpu->submit(
        frameSlot.commands, frameSlot.fence,
        [&](VkCommandBuffer commands) {
        const auto recordStarted = std::chrono::steady_clock::now();
        // UTA-0653 SS 4.2: nothing of this frame starts on the GPU before the
        // frame before it is done with every target and buffer it shares.
        memoryBarrier(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                      VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                      VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
        recordFrame(commands, plan, sunShadows, models, region, fog.constants);
        // SS 6's counts are read on the host once this finishes; the fence
        // alone does not make the compute pass's writes visible to it.
        memoryBarrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
        if (image) swapchain->recordBlit(commands, output, *image, overlay, slot().overlayPixels.handle());
        if (skyFace) recordSkyFaceCopy(commands, region, *skyFace);
        if (mirror) recordMirrorCopy(commands, region);
        if (roomFace) recordRoomFaceCopy(commands, region, *roomFace);
        times.recording = std::chrono::steady_clock::now() - recordStarted;
        },
        image ? frameSlot.acquired : VK_NULL_HANDLE, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
        image ? swapchain->renderedSemaphore(*image) : VK_NULL_HANDLE);
    if (!ran) return ran;
    unsent.impl = nullptr;
    // UTA-0163: a sky face is not the player's frame, so its time steers nothing.
    const bool steers = !aside && config.dynamicResolution && !config.fixedRenderScale && !pinnedRenderScale;
    stats.exposureScale = adapts() ? eye.exposureScale() : 1;
    frameSlot.pending =
        FrameSlot::Pending{frameIndex, steers, adapts() && !mirror, mirror.has_value(), mirrorsAsked, times.started};
    // Returned last: the frame is on the GPU whatever present says, so what
    // the next frame takes from it is kept first (UTA-0718).
    Result<void> presented;
    if (image) presented = swapchain->present(gpu->queue(), *image);
    // UTA-0653 SS 4.4: one frame in flight waits for it here, as before.
    if (framesInFlight == 1) UTA_CHECK(finishSlot(slotIndex));
    UTA_CHECK(pipelines->sceneFailure());

    // UTA-0299: the frame this view is part of is still to come, and keeps the
    // last frame's cameras, movers and fog.
    if (mirror) {
        mirrorTiles = static_cast<std::uint32_t>(plan.draws.size() + sunShadows.draws.size());
        mirrorTimes = times;
        ++frameIndex;
        return {};
    }
    readStats(plan, sunShadows, fog.droppedVolumeLights, scale, times, skyFace || roomFace);
    drawnScale = scale;

    previousViewProj = matrices.viewProj;
    if (keepsReflections()) {
        // UTA-0045: jittered() offsets clip x and y by column 2 times view depth.
        previousProjection = std::array{matrices.drawnProjection[8], matrices.drawnProjection[9],
                                        camera.nearPlane, camera.farPlane};
    }
    previousFlameSeconds = frame.flameSeconds;
    previousModels = std::move(models);
    ++frameIndex;
    if (!skyFace && !roomFace) ++fogFrames;
    drawn = true;
    return presented;
}

/// UTA-0051 SS 4.4: the scale a view draws at. A fixed scale wins over a
/// pinned one, and both over dynamic resolution. A face of the sky is cut from
/// the whole target (UTA-0163).
double Renderer::Impl::scaleFor(bool skyFace, const TierSettings& settings) const {
    // A scale that is not finite reads as full (review-code 2026-10-15).
    const auto clamped = [&](double asked) {
        return std::isfinite(asked) ? std::clamp(asked, settings.minimumRenderScale, 1.0) : 1.0;
    };
    if (skyFace) return 1;
    if (config.fixedRenderScale) return clamped(*config.fixedRenderScale);
    // Only over dynamic resolution: without it or a fixed scale createTargets
    // makes no upscale images, so a reduced region would have nowhere to go.
    if (config.dynamicResolution && pinnedRenderScale) return clamped(*pinnedRenderScale);
    if (config.dynamicResolution) return renderScale;
    return 1;
}

/// The view's FrameData that the camera, the clock, the clusters, the probes,
/// the textures and the sky decide. Writes the cluster bounds.
gpu::FrameData Renderer::Impl::frameDataOf(const ubundle::Bundle& bundle, const Camera& camera, VkExtent2D region,
                                           const ViewMatrices& matrices, double seconds, bool skyFace) {
    gpu::FrameData frame{};
    frame.viewProj = multiply(matrices.drawnProjection, matrices.view);
    frame.viewProjUnjittered = matrices.viewProj;
    frame.previousViewProjUnjittered = previousViewProj.value_or(matrices.viewProj);
    frame.view = matrices.view;
    frame.eye = camera.location;
    frame.exposure = EXPOSURE;
    frame.nearPlane = camera.nearPlane;
    frame.farPlane = camera.farPlane;
    // scene.frag divides by this to find a pixel's cluster, so it is the region's.
    frame.viewportSize = {static_cast<float>(region.width), static_cast<float>(region.height)};
    // UTA-0263 SS 4.4: flames run on the light clock. A float holds it to a
    // millisecond for hours only, so it wraps; a pinned time that is not
    // finite reads as 0.
    frame.flameSeconds = std::isfinite(seconds) ? static_cast<float>(std::fmod(seconds, FLAME_CLOCK_WRAP)) : 0.0f;
    frame.previousFlameSeconds = previousFlameSeconds.value_or(frame.flameSeconds);
    const ClusterGrid grid = clusterGrid(camera, region.width, region.height);
    std::memcpy(slot().clusterBounds.mapped(), grid.bounds.data(), grid.bounds.size() * sizeof(gpu::ClusterBounds));
    frame.clusterGrid = gpu::CLUSTER_GRID;
    frame.clusterDepthScale = grid.depthScale;
    frame.clusterDepthBias = grid.depthBias;
    frame.probeSpacing = probeSpacing;
    frame.probeCount = probeCount;
    frame.probeTableMask = probeTableMask;
    frame.probeLongestRun = probeLongestRun;
    const TextureSlots slots = textureSlots();
    // UTA-0163: a face of the sky is drawn without the sky, which is not drawn yet.
    frame.skyTexture = skyReady && !skyFace ? slots.sky : gpu::NONE;
    frame.skyCapture = skyFace ? 1u : 0u; // UTA-0281
    // UTA-0350 SS 4.4: a painted sky stands in where there is no sky view.
    if (bundle.paintedSky && !skyView) {
        frame.paintedSky = 1;
        frame.paintedSkyTop = bundle.paintedSky->top;
        frame.paintedSkyHorizon = bundle.paintedSky->horizon;
        frame.paintedSkyClouds = bundle.paintedSky->clouds;
        // UTA-0337: the clouds drift with the light clock; the bake took their
        // mean, so the light they give does not move.
        for (std::size_t axis = 0; axis < 2; ++axis)
            frame.paintedSkyDrift[axis] = static_cast<float>(PAINTED_SKY_WIND[axis] * lastLightSeconds);
    }
    // UTA-0337 part 3: the outdoor haze scales to the level, since one
    // distance washes out a wide map's near ground or misses a small map's walls.
    // UTA-0391: a painted sky's recipe may start it further out.
    const OutdoorHaze haze = outdoorHazeOf(
        outdoorExtent, bundle.paintedSky && !skyView ? bundle.paintedSky->hazeStart : OUTDOOR_HAZE_START_SHARE);
    // UTA-0301: a room's picture is drawn before there is one to show in it.
    frame.roomCount = roomsReady ? static_cast<std::uint32_t>(roomViews.size()) : 0;
    for (std::size_t i = 0; i < roomViews.size(); ++i) {
        const auto padded = [](const std::array<float, 3>& v) { return std::array{v[0], v[1], v[2], 0.0f}; };
        frame.rooms[i] = {padded(roomViews[i].eye), padded(roomViews[i].box[0]), padded(roomViews[i].box[1])};
    }
    frame.edgeMist = bundle.mist ? bundle.mist->strength : 0.0f; // UTA-0313
    frame.outdoorHazeStart = haze.start;
    frame.outdoorHazeDepth = haze.depth;
    frame.occlusionTexture = slots.occlusion;   // UTA-0164 SS 4.5
    frame.shadowMaskTexture = slots.shadowMask; // UTA-0326 SS 4.5
    frame.mirrorView = mirrorView ? 1u : 0u;    // UTA-0299
    frame.mirrorTexture = mirrorShown ? slots.mirror : gpu::NONE;
    frame.contactTexture = drawsContact() ? slots.contact : gpu::NONE; // UTA-0054
    const bool trace = keepsReflections() && previousProjection.has_value();
    frame.screenDepth = trace ? slots.screenDepth : gpu::NONE;
    frame.previousDepth = trace ? slots.previousDepth : gpu::NONE;
    frame.previousColour = trace ? slots.previousColour : gpu::NONE;
    if (trace) frame.previousProjection = *previousProjection;
    if (mirrorShown) {
        const std::array<std::uint32_t, 2> drawnPart{mirrorRegion.width, mirrorRegion.height};
        const std::array<std::uint32_t, 2> whole{mirrorImage.desc().width, mirrorImage.desc().height};
        for (std::size_t axis = 0; axis < 2; ++axis) {
            frame.mirrorShare[axis] = static_cast<float>(drawnPart[axis]) / static_cast<float>(whole[axis]);
            frame.mirrorLimit[axis] = (static_cast<float>(drawnPart[axis]) - 0.5f) / static_cast<float>(whole[axis]);
        }
    }
    return frame;
}

/// Each object's model this frame -- the level's, then each mover's -- written
/// with last frame's for the GPU, and which of them mirror.
std::vector<gpu::Mat4> Renderer::Impl::placeObjects(const ubundle::Bundle& bundle) {
    std::vector<gpu::Mat4> models(geometry->objectCount, identity());
    if (bundle.movers)
        for (std::size_t i = 0; i < bundle.movers->size(); ++i) models[i + 1] = moverModel((*bundle.movers)[i]);
    if (previousModels.size() != models.size()) previousModels = models;
    mirrored.assign(models.size(), false);
    for (std::size_t i = 0; i < models.size(); ++i) mirrored[i] = mirrors(models[i]);
    for (std::size_t i = 0; i < models.size(); ++i) {
        const gpu::Object object{models[i], previousModels[i], normalMatrixOf(models[i])};
        std::memcpy(slot().objects.mapped() + i * sizeof(gpu::Object), &object, sizeof(object));
    }
    return models;
}

/// SS 4.8: each light's tiles, and which must be drawn this frame -- a mover
/// that moved redraws the lights whose radius its box, before or after,
/// reaches. A tile's size follows its light's reach alone (UTA-0166), so
/// neither the camera nor the region moves it.
ShadowPlan Renderer::Impl::planShadows(const ubundle::Bundle& bundle, std::span<const gpu::Mat4> models) {
    std::vector<Box> moved;
    if (plannedModels.size() != models.size()) plannedModels.assign(models.begin(), models.end());
    for (std::size_t i = 1; i < models.size(); ++i) {
        if (models[i] == plannedModels[i]) continue;
        moved.push_back(worldBox(moverBounds[i - 1], plannedModels[i]));
        moved.push_back(worldBox(moverBounds[i - 1], models[i]));
    }
    plannedModels.assign(models.begin(), models.end());
    return shadowPlanner.plan(directLights(bundle), moved, nearLights);
}

/// UTA-0339: the movers this view's sunlight is shaded by, and which of their
/// tiles must be drawn.
SunShadowPlan Renderer::Impl::planSunShadows(const ubundle::Bundle& bundle, std::span<const gpu::Mat4> models,
                                             const gpu::Mat4& viewProj, const Camera& camera) {
    if (!sunShadowPlanner.any() || !bundle.lights || !enabled(Feature::MoverSunShadows, tier)) return {};
    const auto sun = std::ranges::find(*bundle.lights, ubundle::SUN_EFFECT, &ubundle::Light::effect);
    if (sun == bundle.lights->end()) return {};
    return sunShadowPlanner.plan(*sun, models, viewProj, camera.location);
}

/// Each light's shadow faces from the plan, then the flashlight, last so it
/// holds no tile (UTA-0015 SS 4.5).
void Renderer::Impl::placeLights(gpu::FrameData& frame, std::vector<gpu::Light>& frameLights, const ShadowPlan& plan,
                                 const Camera& camera) {
    for (std::size_t i = 0; i < frameLights.size(); ++i) {
        frameLights[i].shadowFace = plan.firstFace[i];
        frameLights[i].shadowFaceCount = plan.faceCount[i];
    }
    std::uint32_t flashlight = gpu::NONE;
    if (camera.flashlight) {
        flashlight = static_cast<std::uint32_t>(frameLights.size());
        frameLights.push_back(flashlightOf(camera));
    }
    // UTA-0470: none while the sky is captured, which is kept for the map's life.
    frame.flashFirst = static_cast<std::uint32_t>(frameLights.size());
    // Nor while a room is (UTA-0301).
    if (frame.skyCapture == 0 && !roomCapturing) std::ranges::copy(flashesOf(blasts), std::back_inserter(frameLights));
    frame.flashCount = static_cast<std::uint32_t>(frameLights.size()) - frame.flashFirst;
    frame.lightCount = static_cast<std::uint32_t>(frameLights.size());
    frame.flashlight = flashlight; // UTA-0326 SS 4.5
    // UTA-0338 SS 4.5: applySun put the sun last in LITE, if the bundle has one.
    frame.sun = gpu::NONE;
    for (std::size_t i = 0; i < frameLights.size(); ++i)
        if (frameLights[i].effect == ubundle::SUN_EFFECT) frame.sun = static_cast<std::uint32_t>(i);
}

/// The zone the camera is in (UTA-0089 SS 4.2): its pan speeds, its water and
/// its ViewFog. Returns its index.
std::uint8_t Renderer::Impl::placeViewZone(gpu::FrameData& frame, const ubundle::Bundle& bundle,
                                           const Camera& camera) {
    const std::size_t zoneCount = bundle.zones ? bundle.zones->size() : 1;
    const std::uint8_t cameraZone = bundle.rooms ? ubundle::zoneAt(*bundle.rooms, camera.location, zoneCount) : 0;
    frame.cameraZone = cameraZone;
    // An empty ZONE list is no list, as upload treats it.
    viewZone = bundle.zones && !bundle.zones->empty()
                   ? (*bundle.zones)[cameraZone < bundle.zones->size() ? cameraZone : 0]
                   : ubundle::Zone{};
    cameraPanSpeed = viewZone.panSpeed;
    frame.cameraUnderwater = viewZone.water; // UTA-0215 SS 4.3
    // UTA-0215 SS 4.8: the light the output stage shows as ViewFog. The tone map
    // is the identity this low, so only the sRGB decode and the exposure undo.
    for (std::size_t c = 0; c < 3; ++c) {
        const double shown = std::clamp(static_cast<double>(viewZone.viewFog[c]), 0.0, 1.0);
        const double light = shown <= 0.04045 ? shown / 12.92 : std::pow((shown + 0.055) / 1.055, 2.4);
        frame.waterFog[c] = static_cast<float>(config.linearOutput ? light : light / EXPOSURE);
    }
    return cameraZone;
}

/// UTA-0330: the open sea, panned as its batch is; none in the sky's own faces,
/// or in a mirror's view, which looks out from below the level's sheet.
void Renderer::Impl::placeOpenSea(gpu::FrameData& frame, const ubundle::Bundle& bundle, bool skyFace, bool mirrorView) {
    frame.seaMaterial = gpu::NONE;
    if (!openSea || skyFace || mirrorView || frame.outdoorHazeDepth <= 0) return;
    const std::array<float, 2> speed = bundle.zones && openSea->zone < bundle.zones->size()
                                           ? (*bundle.zones)[openSea->zone].panSpeed
                                           : std::array<float, 2>{1, 1};
    const auto pan = [&](std::size_t axis) {
        // As UTA-0269's batches pan: in double, then its fraction.
        const double panned = std::fmod(
            static_cast<double>(openSea->panRate[axis]) * static_cast<double>(speed[axis]) * lastLightSeconds, 1.0);
        return std::isfinite(panned) ? static_cast<float>(panned) : 0.0F;
    };
    frame.seaMaterial = materials->indexOf(openSea->material);
    frame.seaHeight = openSea->height;
    frame.seaU = {openSea->u[0], openSea->u[1], openSea->u[2] + pan(0),
                  (openSea->polyFlags & gpu::PF_TRANSLUCENT) == 0 ? 1.0F : 0.0F};
    frame.seaV = {openSea->v[0], openSea->v[1], openSea->v[2] + pan(1),
                  (openSea->polyFlags & gpu::PF_UNLIT) != 0 ? 1.0F : 0.0F};
}

/// UTA-0337: the sky's layers, panned at the sky zone's speeds as the faces
/// would have drawn them now. Laid over the sky only once its faces and every
/// layer's light are in; while they are captured, the planes still tell a
/// layer's sheet from the batch's others.
void Renderer::Impl::placeSkyLayers(gpu::FrameData& frame, const ubundle::Bundle& bundle, const Camera& camera,
                                    VkExtent2D region, bool skyFace) {
    // UTA-0330's sea takes its mip by it too, under a painted sky as well.
    frame.skyPixelAngle = static_cast<float>(2.0 * std::tan(camera.verticalFovDegrees * std::numbers::pi / 360.0)
                                             / static_cast<double>(region.height));
    if (!skyView) return;
    const std::array<float, 2> speed = bundle.zones && skyLayers.zone < bundle.zones->size()
                                           ? (*bundle.zones)[skyLayers.zone].panSpeed
                                           : std::array<float, 2>{1, 1};
    frame.skyOrigin = {skyView->location[0], skyView->location[1], skyView->location[2], 0};
    frame.skyLayerCapture = skyFace ? skyLayerCapture : 0;
    frame.skyLayerCount = skyReady && !skyFace ? static_cast<std::uint32_t>(skyLayers.layers.size()) : 0;
    const std::uint32_t firstLight = textureSlots().firstSkyLayerLight;
    for (std::size_t i = 0; i < skyLayers.layers.size(); ++i) {
        const SkyLayer& layer = skyLayers.layers[i];
        gpu::SkyLayer& out = frame.skyLayers[i];
        out.plane = layer.plane;
        out.u = layer.u;
        out.v = layer.v;
        for (std::size_t axis = 0; axis < 2; ++axis) {
            // As UTA-0269's batches pan: in double, then its fraction.
            const double pan = std::fmod(
                static_cast<double>(layer.panRate[axis]) * static_cast<double>(speed[axis]) * lastLightSeconds, 1.0);
            out.pan[axis] = std::isfinite(pan) ? static_cast<float>(pan) : 0.0F;
        }
        out.material = materials->indexOf(layer.material);
        out.light = firstLight + static_cast<std::uint32_t>(i);
        out.kind = layer.kind;
        out.reach = layer.reach;
        out.clouds = layer.clouds && enabled(Feature::CloudSheets, tier) ? 1u : 0u;
        out.cloudSteps = layer.clouds && enabled(Feature::CloudDepth, tier) ? cloudStepsOf(tier) : 0u;
    }
}

/// UTA-0015 SS 4.4: which volumetric lights glow, from the camera's zone,
/// written for the fog's passes, and the constants those passes take.
FogSetup Renderer::Impl::fogSetupOf(const ubundle::Bundle& bundle, const Camera& camera, VkExtent2D region,
                                    std::span<const gpu::Light> frameLights, std::uint8_t cameraZone, bool skyFace) {
    const std::array<ubundle::Zone, 1> noZone{};
    const std::span<const ubundle::Zone> zoneSpan =
        bundle.zones ? std::span<const ubundle::Zone>(*bundle.zones) : std::span<const ubundle::Zone>(noZone);
    const VolumeLightChoice glowing = volumeLights(frameLights, lightZones, cameraZone, zoneSpan, camera.location);
    if (!glowing.indices.empty())
        std::memcpy(slot().volumeLightIndices.mapped(), glowing.indices.data(),
                    glowing.indices.size() * sizeof(std::uint32_t));
    const double tanVertical = std::tan(camera.verticalFovDegrees * std::numbers::pi / 360.0);
    FogSetup setup;
    setup.droppedVolumeLights = glowing.dropped;
    gpu::FogConstants& fog = setup.constants;
    fog.viewToWorld = viewToWorldOf(camera);
    fog.tanHalfFov = {static_cast<float>(tanVertical * region.width / region.height), static_cast<float>(tanVertical)};
    fog.volumeLightCount = static_cast<std::uint32_t>(glowing.indices.size());
    fog.hazeScale = config.hazeScale;
    // UTA-0356: frame k since a cut samples each froxel at the R3 sequence's
    // k-th point (Roberts, "The Unreasonable Effectiveness of Quasirandom
    // Sequences", 2018) from the centre. A sky face is its own single frame.
    // UTA-0352: past frame 0 a froxel is lit every second frame, so it keeps a
    // running mean of its first five samples, then 0.2 of each new one.
    const std::uint64_t fogFrame = skyFace ? 0 : fogFrames;
    constexpr std::array<double, 3> R3{0.8191725133961645, 0.6710436067037893, 0.5497004779019703};
    for (std::size_t a = 0; a < R3.size(); ++a) {
        const double at = 0.5 + static_cast<double>(fogFrame) * R3[a];
        fog.jitter[a] = static_cast<float>(at - std::floor(at));
    }
    fog.jitter[3] = static_cast<float>(fogFrame & 1u);
    const std::uint64_t samples = (fogFrame + 1) / 2 + 1;
    fog.historyWeight = static_cast<float>(std::max(1.0 / static_cast<double>(samples), 0.2));
    return setup;
}

/// The lights, the shadow faces and then the FrameData, written for the GPU.
/// The lights and shadow faces are the only per-frame writes sized by upload
/// to what the bundle held then; the cluster, object and volume-light writes
/// have sizes fixed at creation or by the geometry. The sky's six faces
/// follow the lights', and UTA-0339's movers' faces those, so they count
/// against the room.
Result<void> Renderer::Impl::uploadFrame(gpu::FrameData& frame, std::span<const gpu::Light> frameLights,
                                         const ShadowPlan& plan, const SunShadowPlan& sunShadows) {
    if (frameLights.size() > lightCapacity || plan.faces.size() + 6 + sunShadows.faces.size() > shadowFaceCapacity)
        return fail(ErrorCode::InvalidArgument, "the bundle's drawn lights outgrew the buffers its upload sized; "
                                                "it changed in place without a reload");
    if (!frameLights.empty()) std::memcpy(slot().lights.mapped(), frameLights.data(), frameLights.size() * sizeof(gpu::Light));
    if (!plan.faces.empty())
        std::memcpy(slot().shadowFaces.mapped(), plan.faces.data(), plan.faces.size() * sizeof(gpu::ShadowFace));
    frame.shadowFaceCount = static_cast<std::uint32_t>(plan.faces.size());
    // UTA-0163: the sky's six faces follow the lights'.
    frame.skyFirstFace = frame.shadowFaceCount;
    if (skyView)
        for (std::uint32_t face = 0; face < 6; ++face) {
            const gpu::ShadowFace sample = skyFaceSample(face);
            std::memcpy(slot().shadowFaces.mapped() + (frame.skyFirstFace + face) * sizeof(gpu::ShadowFace), &sample,
                        sizeof(sample));
        }
    // UTA-0339: and the movers' faces the sky's.
    frame.sunFirstFace = frame.skyFirstFace + 6;
    frame.sunFaceCount = static_cast<std::uint32_t>(sunShadows.faces.size());
    if (!sunShadows.faces.empty())
        std::memcpy(slot().shadowFaces.mapped() + frame.sunFirstFace * sizeof(gpu::ShadowFace), sunShadows.faces.data(),
                    sunShadows.faces.size() * sizeof(gpu::ShadowFace));
    std::memcpy(slot().frameData.mapped(), &frame, sizeof(frame));
    return {};
}

/// UTA-0163: the target's central square, which the face camera made span 90
/// degrees, into the face's cell of the sky texture -- or, UTA-0337, a layer's
/// light into that layer's faces.
void Renderer::Impl::recordSkyFaceCopy(VkCommandBuffer commands, VkExtent2D region, std::uint32_t skyFace) {
    const std::uint32_t side = std::min(region.width, region.height);
    const auto x0 = static_cast<std::int32_t>((region.width - side) / 2);
    const auto y0 = static_cast<std::int32_t>((region.height - side) / 2);
    const auto column = static_cast<std::int32_t>(skyFace % SKY_COLUMNS * SKY_FACE_SIZE);
    const auto row = static_cast<std::int32_t>(skyFace / SKY_COLUMNS * SKY_FACE_SIZE);
    const auto size = static_cast<std::int32_t>(SKY_FACE_SIZE);
    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[0] = {x0, y0, 0};
    blit.srcOffsets[1] = {x0 + static_cast<std::int32_t>(side), y0 + static_cast<std::int32_t>(side), 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.dstOffsets[0] = {column, row, 0};
    blit.dstOffsets[1] = {column + size, row + size, 1};
    hdr.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    Image& target = skyLayerCapture == 0 ? sky : skyLayerLights[skyLayerCapture - 1];
    target.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vkCmdBlitImage(commands, hdr.handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target.handle(),
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
    target.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

/// UTA-0299: the mirrored view just drawn, for the frame after it to sample.
void Renderer::Impl::recordMirrorCopy(VkCommandBuffer commands, VkExtent2D region) {
    copySceneTarget(commands, hdr, mirrorImage, region);
    mirrorImage.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    mirrorRegion = region;
}

/// UTA-0301: the target's central square, which the face camera made span 90
/// degrees, into its layer of its room's cube map.
void Renderer::Impl::recordRoomFaceCopy(VkCommandBuffer commands, VkExtent2D region, std::uint32_t roomFace) {
    const auto side = static_cast<std::int32_t>(std::min(region.width, region.height));
    const auto x0 = (static_cast<std::int32_t>(region.width) - side) / 2;
    const auto y0 = (static_cast<std::int32_t>(region.height) - side) / 2;
    const auto size = static_cast<std::int32_t>(ROOM_FACE_SIZE);
    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[0] = {x0, y0, 0};
    blit.srcOffsets[1] = {x0 + side, y0 + side, 1};
    blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, roomFace / 6 * 6 + roomCubeLayer(roomFace % 6), 1};
    blit.dstOffsets[1] = {size, size, 1};
    hdr.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    roomPictures.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vkCmdBlitImage(commands, hdr.handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, roomPictures.handle(),
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
    roomPictures.transition(commands, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

/// SS 6's stats of the frame just finished, and UTA-0351's GPU step times.
void Renderer::Impl::readStats(const ShadowPlan& plan, const SunShadowPlan& sunShadows,
                               std::uint32_t droppedVolumeLights, double scale, const FrameTimes& times, bool skyFace) {
    // UTA-0653 SS 4.4: the host's figures, this frame's. The GPU's are the
    // newest finished frame's, which finishSlot writes.
    stats.unshadowedLights = plan.unshadowed;
    // UTA-0299: with the mirrored view's, which is part of this frame.
    const FrameTimes aside = std::exchange(mirrorTimes, {});
    stats.renderedShadowTiles =
        static_cast<std::uint32_t>(plan.draws.size() + sunShadows.draws.size()) + std::exchange(mirrorTiles, 0u);
    stats.droppedVolumeLights = droppedVolumeLights;
    stats.tier = tier;
    stats.renderScale = scale;
    // UTA-0352: a sky face's draw made no bundle check of its own.
    using Milliseconds = std::chrono::duration<double, std::milli>;
    stats.prepareMilliseconds =
        Milliseconds(times.started - times.viewStarted + (aside.started - aside.viewStarted) + (skyFace ? std::chrono::steady_clock::duration{} : bundleCheck))
            .count();
    stats.recordMilliseconds = Milliseconds(times.recording + aside.recording).count();
    stats.waitMilliseconds = Milliseconds(times.waiting + aside.waiting).count();
}

Result<std::vector<std::byte>> Renderer::readback(Target target) {
    // Both paths. The presenting path draws into impl.output too and blits THAT
    // into the acquired swapchain image (Swapchain::recordBlit), so the pixels
    // are here either way, once finishAll has waited for the frame. UTA-0191's
    // capture folder is what needed the presented frame.
    Impl& impl = *impl_;
    if (!impl.drawn) return fail(ErrorCode::InvalidArgument, "readback before any frame was drawn");
    UTA_CHECK(impl.finishAll()); // UTA-0653 SS 4.4: the frame may still be on the GPU
    if (impl.lastDrawSkipped)
        return fail(ErrorCode::InvalidArgument,
                    "readback after a skipped frame: the pixels are an older frame's, not the last draw's");
    if (target != Target::Colour && impl.drawnScale < 1.0)
        return fail(ErrorCode::InvalidArgument,
                    std::format("{} readback after a frame drawn at scale {}: its region is smaller than the "
                                "target (UTA-0051 SS 4.4)",
                                target == Target::Velocity ? "velocity" : "emission", impl.drawnScale));

    Image& image = target == Target::Colour ? impl.output : target == Target::Velocity ? impl.velocity : impl.emission;
    const std::size_t pixels = static_cast<std::size_t>(impl.config.width) * impl.config.height;
    // RGBA8 and RG16F are both four bytes a pixel; the emission's RGBA16F is eight.
    const std::size_t bytesPerPixel = target == Target::Emission ? 8 : 4;
    UTA_TRY(Buffer host, Buffer::create(*impl.gpu, pixels * bytesPerPixel, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                        BufferMemory::HostRead));
    UTA_CHECK(impl.gpu->run([&](VkCommandBuffer commands) {
        image.transition(commands, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {impl.config.width, impl.config.height, 1};
        vkCmdCopyImageToBuffer(commands, image.handle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, host.handle(), 1, &copy);
        memoryBarrier(commands, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT);
    }));

    if (target == Target::Colour) return std::vector<std::byte>(host.mapped(), host.mapped() + pixels * 4);

    // The float targets: each channel a 16-bit half, widened to a float.
    const std::size_t halves = pixels * bytesPerPixel / sizeof(std::uint16_t);
    std::vector<std::byte> floats(halves * sizeof(float));
    for (std::size_t i = 0; i < halves; ++i) {
        std::uint16_t half = 0;
        std::memcpy(&half, host.mapped() + i * 2, sizeof(half));
        const float value = halfToFloat(half);
        std::memcpy(floats.data() + i * sizeof(float), &value, sizeof(value));
    }
    return floats;
}

FrameStats Renderer::lastFrameStats() const noexcept { return impl_->stats; }

Result<void> Renderer::finish() { return impl_->finishAll(); }

Result<void> Renderer::releaseTextureBytes(ubundle::Bundle& bundle) {
    Impl& impl = *impl_;
    if (!impl.geometry || !(shapeOf(bundle) == impl.shape))
        return fail(ErrorCode::InvalidArgument, "texture bytes are released only from the bundle last uploaded");
    if (bundle.textures)
        for (ubundle::CompressedTexture& texture : *bundle.textures) std::vector<std::byte>().swap(texture.blocks);
    impl.shape = shapeOf(bundle); // its sample now reads the emptied blocks
    return {};
}

std::vector<FinishedFrame> Renderer::takeFinishedFrames() { return std::exchange(impl_->finishedFrames, {}); }

void Renderer::setJitter(bool enabled) noexcept { impl_->jitter = enabled; }

void Renderer::cut() noexcept {
    impl_->previousProjection.reset();
    impl_->previousViewProj.reset();
    impl_->previousFlameSeconds.reset();
    impl_->fogFrames = 0;
    impl_->mirrorCamera.reset(); // every mirror may be seen from here
    impl_->forgetScene(); // UTA-0300
}

void Renderer::setLinearOutput(bool enabled) noexcept { impl_->config.linearOutput = enabled; }

void Renderer::setOverlayText(std::string text) { impl_->overlayText = std::move(text); }

void Renderer::setCrosshair(bool shown, double up) {
    impl_->crosshair = shown;
    impl_->crosshairUp = up;
}

void Renderer::setOverlayLabels(std::vector<OverlayLabel> labels) { impl_->overlayLabels = std::move(labels); }

void Renderer::setShapes(std::span<const Shape> shapes) { impl_->shapes.assign(shapes.begin(), shapes.end()); }

void Renderer::setBlasts(std::span<const Blast> blasts) { impl_->blasts.assign(blasts.begin(), blasts.end()); }

/// UTA-0470: this frame's explosions into blastInstances. None in a face of the sky.
Result<void> Renderer::Impl::placeBlasts(const ubundle::Bundle& bundle, const Camera& camera, bool skyFace) {
    blastCount = 0;
    if (blasts.empty() || skyFace) return {};
    std::vector<gpu::BlastInstance> instances =
        blastInstances(blasts, camera.location, config.linearOutput ? 1.0f : 1.0f / EXPOSURE);
    if (instances.empty()) return {};
    const std::size_t zoneCount = bundle.zones ? bundle.zones->size() : 1;
    for (gpu::BlastInstance& blast : instances)
        blast.zone = bundle.rooms ? ubundle::zoneAt(*bundle.rooms, blast.centre, zoneCount) : 0;
    const VkDeviceSize bytes = instances.size() * sizeof(gpu::BlastInstance);
    Buffer& held = slot().blastInstances;
    if (held.handle() == VK_NULL_HANDLE || held.size() < bytes) {
        // This slot's last frame was waited for (beginSlot), so its old buffer is free to go.
        held.reset();
        UTA_TRY(held, Buffer::create(*gpu, std::max<VkDeviceSize>(2 * bytes, 16 * sizeof(gpu::BlastInstance)),
                                     VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, BufferMemory::HostWrite));
    }
    std::memcpy(held.mapped(), instances.data(), bytes);
    blastCount = static_cast<std::uint32_t>(instances.size());
    return {};
}

/// UTA-0019 SS 4.8: this frame's shapes into shapeInstances, and the runs and
/// constants recordShapes draws them with. None in a face of the sky.
Result<void> Renderer::Impl::placeShapes(const gpu::FrameData& frame, const Camera& camera, VkExtent2D region,
                                         bool skyFace) {
    shapeRuns.clear();
    if (shapes.empty() || skyFace) return {};
    std::vector<gpu::ShapeInstance> instances;
    shapeRuns = packShapes(shapes, camera.location, config.linearOutput ? 1.0f : 1.0f / EXPOSURE, instances);
    if (instances.empty()) return {};
    const VkDeviceSize bytes = instances.size() * sizeof(gpu::ShapeInstance);
    if (slot().shapeInstances.handle() == VK_NULL_HANDLE || slot().shapeInstances.size() < bytes) {
        // This slot's last frame was waited for (beginSlot), so its old buffer is free to go.
        // Grown with room to spare, so a count that creeps up does not remake it each frame.
        slot().shapeInstances.reset();
        UTA_TRY(slot().shapeInstances, Buffer::create(*gpu, std::max<VkDeviceSize>(2 * bytes, 64 * sizeof(gpu::ShapeInstance)),
                                               VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, BufferMemory::HostWrite));
    }
    std::memcpy(slot().shapeInstances.mapped(), instances.data(), bytes);
    shapeConstants.viewProj = frame.viewProj;
    shapeConstants.eye = camera.location;
    shapeConstants.pixelAngle = static_cast<float>(
        2.0 * std::tan(camera.verticalFovDegrees * std::numbers::pi / 360.0) / static_cast<double>(region.height));
    shapeConstants.minimumHalfPixels = LINE_MINIMUM_HALF_PIXELS;
    return {};
}

/// UTA-0321: this frame's coronas into `coronas`, flickering with their
/// lights. None in a face of the sky, which is a picture of the sky, not a view.
Result<void> Renderer::Impl::placeCoronas(const ubundle::Bundle& bundle, const Camera& camera, double seconds,
                                          bool skyFace) {
    coronaCount = 0;
    if (skyFace || !enabled(Feature::Coronas, tier)) return {};
    const std::vector<gpu::CoronaInstance> instances =
        coronaInstances(bundle, seconds, [this](const std::string& id) { return materials->find(id); }, camera.location);
    if (instances.empty()) return {};
    const VkDeviceSize bytes = instances.size() * sizeof(gpu::CoronaInstance);
    if (slot().coronas.handle() == VK_NULL_HANDLE || slot().coronas.size() < bytes) {
        // This slot's last frame was waited for (beginSlot), so its old buffer is free to go.
        slot().coronas.reset();
        UTA_TRY(slot().coronas, Buffer::create(*gpu, bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, BufferMemory::HostWrite));
    }
    std::memcpy(slot().coronas.mapped(), instances.data(), bytes);
    coronaCount = static_cast<std::uint32_t>(instances.size());
    return {};
}

Result<void> Renderer::Impl::holdOverlayPixels(std::uint64_t pixels) {
    const VkDeviceSize bytes = 2 * pixels * 4;
    // Exactly, not at least: the copies find the white texels `pixels` in, so
    // a buffer kept from a larger layout would hand a smaller one black for
    // white (UTA-0472: the text went black when a shorter weapon name came up).
    if (slot().overlayPixels.handle() != VK_NULL_HANDLE && slot().overlayPixelsHeld == pixels) return {};
    // This slot's last frame was waited for (beginSlot), so its old buffer is free to go.
    UTA_TRY(slot().overlayPixels, Buffer::create(*gpu, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, BufferMemory::HostWrite));
    std::byte* const texels = slot().overlayPixels.mapped();
    for (std::uint64_t i = 0; i < pixels; ++i) { // opaque black, then opaque white
        std::memcpy(texels + i * 4, "\x00\x00\x00\xff", 4);
        std::memcpy(texels + (pixels + i) * 4, "\xff\xff\xff\xff", 4);
    }
    slot().overlayPixelsHeld = pixels;
    return {};
}

double Renderer::lightSeconds() const noexcept { return impl_->lastLightSeconds; }

bool Renderer::validating() const noexcept { return impl_->gpu->validating(); }

bool Renderer::halfPrecisionUpscale() const noexcept { return impl_->gpu->halfPrecision(); }

std::string Renderer::deviceName() const { return impl_->gpu->name(); }

std::vector<ShaderStatistics> Renderer::shaderStatistics() const { return impl_->pipelines->statistics(); }

void Renderer::pinLightSeconds(double seconds) noexcept { impl_->pinnedLightSeconds = seconds; }

void Renderer::unpinLightSeconds() noexcept { impl_->pinnedLightSeconds.reset(); }

void Renderer::pinRenderScale(double scale) noexcept { impl_->pinnedRenderScale = scale; }

void Renderer::unpinRenderScale() noexcept { impl_->pinnedRenderScale.reset(); }

Result<void> Renderer::resize(std::uint32_t width, std::uint32_t height) {
    if (width == 0 || height == 0)
        return fail(ErrorCode::InvalidArgument, std::format("a {}x{} target has no pixels to draw", width, height));
    Impl& impl = *impl_;
    if (width == impl.config.width && height == impl.config.height) return {};
    impl.config.width = width;
    impl.config.height = height;
    impl.resized = true;
    impl.drawn = false; // the last frame is another size, so there is none to read back
    return {};
}

} // namespace uta::urender
