// A bundle's materials on the GPU -- docs/specs/UTA-0014-vulkan-draw-path.md
// SS 4.5 and SS 4.10.
//
// INTERNAL (includes Vulkan).
//
// A MATS record carries no maps of its own; its maps are the TEXS
// entries named `<id>:<map>` (UTA-0011 SS 4.10). Every map is one entry in a
// bindless texture array, and a material is a record of indices into it.
//
// NOTHING IS SKIPPED FOR BEING MISSING. An empty id, an id MATS does not
// carry, and a MATS id with no maps all draw with the built-in default
// material, so a bake that lost a material is visible instead of invisible;
// each id is logged once rather than per frame (SS 6).

#pragma once

#include "core/Error.h"
#include "ubundle/Bundle.h"
#include "ufire/Fire.h"
#include "urender/Device.h"
#include "urender/Renderer.h"
#include "urender/Resources.h"
#include "urender/ShaderTypes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace uta::urender {

/// Index 0 in every MaterialSet: the built-in material.
inline constexpr std::uint32_t DEFAULT_MATERIAL = 0;

/// UTA-0286 SS 4.4: the most steps an unpinned draw runs a fire, so a stalled
/// frame does not stall the next.
inline constexpr std::uint64_t FIRE_CATCH_UP_STEPS = 16;

/// The most steps a pinned light time replays a fire to: a pinned time may be
/// huge (UTA-0217), and replaying it all would stall the draw, or overflow the
/// cast past 2^64 (review-code 2026-10-15). 65536 steps is over 18 minutes
/// at the 60-a-second cap.
inline constexpr std::uint64_t FIRE_PINNED_STEP_LIMIT = 65536;

/// Where each texture's bytes start in a staging buffer, and the
/// buffer's size: each start rounded up to 16 bytes, BC5's and BC7's block and
/// a multiple of every other format's, as vkCmdCopyBufferToImage requires of
/// bufferOffset. A plain running total put a BC7 texture after a BC4 one 8
/// bytes off (review-code 2026-10-15).
struct StagingLayout {
    std::vector<VkDeviceSize> starts;
    VkDeviceSize total = 0;
};
[[nodiscard]] StagingLayout stagingLayout(const std::vector<std::size_t>& sizes);

/// UTA-0545: the textures cut into consecutive runs, each [first, end), whose
/// stagingLayout stays within `maxAllocation`, the device's
/// maxMemoryAllocationSize, so no staging buffer passes it. A texture larger
/// than that alone is refused.
[[nodiscard]] Result<std::vector<std::pair<std::size_t, std::size_t>>> stagingRuns(
    const std::vector<std::size_t>& sizes, VkDeviceSize maxAllocation);

/// UTA-0545: what one image needs of memory, for planBlocks.
struct ImageNeed {
    std::uint32_t type;
    VkDeviceSize size;
    VkDeviceSize alignment;
};

/// UTA-0545: the memory blocks images are bound into, and where each sits.
struct BlockPlan {
    struct Block {
        std::uint32_t type;
        VkDeviceSize size;
    };
    struct Placement {
        std::size_t block; ///< an index into blocks
        VkDeviceSize offset;
    };
    std::vector<Block> blocks;
    std::vector<Placement> placements; ///< one per image, in order
};

/// UTA-0545: images bound into blocks of their memory type, in order. A new
/// block of that type begins where the next image would take the open one
/// past `maxAllocation`, the device's maxMemoryAllocationSize. An image
/// larger than that alone is refused.
[[nodiscard]] Result<BlockPlan> planBlocks(std::span<const ImageNeed> images, VkDeviceSize maxAllocation);

/// UTA-0451: a roughness map at umat's default -- baseRoughness 191, moved at
/// most 32 by the height (umat::roughnessOf) -- reaches no lower than 159. A
/// material whose map reaches below this, 8 under for BC4's error, can show a
/// highlight, and so can a metal; the rest draw without (MaterialSet::isGlossy).
inline constexpr std::uint8_t GLOSSY_BELOW = 151;

/// UTA-0451: a value no texel of `texture`'s top level is below, read from its
/// blocks' endpoints and indices without decoding them. Exact for a block whose
/// texels reach its lower endpoint, and lower otherwise. 0 for a texture that
/// is not BC4, or whose bytes are short, so either counts as glossy.
[[nodiscard]] std::uint8_t bc4Floor(const ubundle::CompressedTexture& texture) noexcept;

/// UTA-0315: how many repeats a triangle must span along u and along v before
/// its material's repeats are flattened. Two shows a repeat beside its own
/// copy both ways; a sign or panel drawn once spans one, and a trim run down a
/// corridor spans one across.
inline constexpr float DETILE_MIN_REPEATS = 2.0F;

/// UTA-0315: the ids of the materials some triangle of the level or of a mover
/// spans DETILE_MIN_REPEATS of, along u and along v, in one triangle -- a
/// floor or a wide wall, where the same patch in every repeat reads as a grid.
/// A Wet liquid's batch is judged whole, across all its triangles.
[[nodiscard]] std::unordered_set<std::string> widelyRepeated(const ubundle::Bundle& bundle);

class MaterialSet {
public:
    /// Upload every map `bundle`'s materials name, and the defaults. The
    /// default base is magenta with `showMissing`, else neutral grey (UTA-0177).
    /// `places` holds the LIQUID_PLACE_* of each liquid that has one, by id.
    [[nodiscard]] static Result<MaterialSet> upload(Gpu& gpu, const ubundle::Bundle& bundle, bool showMissing,
                                                    const std::unordered_map<std::string, std::uint32_t>& places = {});

    /// The material a batch naming `id` draws with.
    [[nodiscard]] std::uint32_t indexOf(const std::string& id);
    /// UTA-0510: the material MATS carries as `id`, or gpu::NONE, saying
    /// nothing: a corona with no picture of its own is not a missing one.
    [[nodiscard]] std::uint32_t find(const std::string& id) const;

    /// UTA-0273 SS 4.1: whether the material `indexOf` returned as `index`
    /// is a Wet or Wave liquid that is not drawn as flame; false past the end.
    [[nodiscard]] bool isWater(std::uint32_t index) const noexcept;
    /// UTA-0451: whether that material can show a highlight, so it draws with
    /// them (Pipelines::sceneFor); false past the end.
    [[nodiscard]] bool isGlossy(std::uint32_t index) const noexcept;

    [[nodiscard]] const std::vector<Image>& textures() const noexcept { return textures_; }
    [[nodiscard]] const Buffer& records() const noexcept { return records_; }

    /// UTA-0263 SS 4.2: the first FLAME_RAMPS entry of MATS record `record`'s
    /// flame look, or gpu::NONE where it has none or there is no such record.
    [[nodiscard]] std::uint32_t rampOf(std::uint32_t record) const noexcept;
    /// Every flame look's eight entries; one zero entry where there is none.
    [[nodiscard]] const Buffer& ramps() const noexcept { return ramps_; }
    /// UTA-0105 SS 4.4: every liquid look, in MATS order; one zero entry where
    /// there is none.
    [[nodiscard]] const Buffer& liquids() const noexcept { return liquids_; }

    /// UTA-0286 SS 4.4: run every fire look to `seconds` of light time and
    /// colour each one that stepped into the staging buffer. A light time
    /// below the steps already run restarts the fire from its primed state;
    /// unpinned, a fire runs at most FIRE_CATCH_UP_STEPS a call.
    /// UTA-0653: into frame slot `slot`'s staging buffer, which its last
    /// frame is done with.
    void advanceFires(double seconds, bool pinned, std::size_t slot);
    /// Record the copies of every picture advanceFires changed, from the
    /// staging buffer of the same `slot`.
    void recordFireUploads(VkCommandBuffer commands, std::size_t slot);

private:
    /// UTA-0286 SS 4.4: one fire look's replay, drawn into `texture`.
    struct FireReplay {
        std::uint32_t texture = 0;
        ufire::Fire primed;
        ufire::Fire fire;
        std::vector<std::uint8_t> before; ///< UTA-0290: the heat its last step started from
        std::array<std::array<std::uint8_t, 3>, 256> palette{};
        bool masked = false;
        double stepsPerSecond = 0;
        std::uint64_t stepsRun = 0;
        VkDeviceSize stagingOffset = 0;
        bool changed = false;
    };

    std::vector<MemoryBlock> blocks_; ///< declared before the images bound into them
    std::vector<Image> textures_;
    Buffer records_;
    Buffer ramps_;
    Buffer liquids_;
    std::vector<FireReplay> fires_;
    std::array<Buffer, FRAMES_IN_FLIGHT> fireStaging_; ///< UTA-0653: one a frame slot
    std::vector<std::uint32_t> rampByRecord_; ///< by MATS index
    std::vector<bool> waterByIndex_; ///< UTA-0273: by indexOf's index
    std::vector<bool> glossyByIndex_; ///< UTA-0451: by indexOf's index
    std::unordered_map<std::string, std::uint32_t> byId_;
    std::unordered_set<std::string> reported_;
};

} // namespace uta::urender
