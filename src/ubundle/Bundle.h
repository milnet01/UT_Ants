// The `.utab` container: the header, the section table, and the origin field.
//
// docs/specs/UTA-0008-bundle-container-and-origin.md.
//
// SCOPE: the file layout and its version, never the meaning of a section's
// contents. This library links uta_core, uta_umap and uta_unav and NOTHING
// else -- INV-10, asserted at configure time in src/ubundle/CMakeLists.txt.
// It must not reach uta_upkg: docs/design.md rule 2 keeps the package reader
// out of every runtime target, and ut-ants links this library to load a
// bundle (UTA-0016).
//
// NO FILE I/O HAPPENS HERE, but for one call. `read` takes bytes the caller
// owns and `write` returns a vector; opening files is uta::fs's. That is what
// lets every case in tests/unit/ run without a filesystem. The one call is
// TileAnswers.h's applyTileAnswersFile, which reads the player's answers
// where a bundle is loaded (UTA-0277 SS 4.3; UTA-0008 SS 4.1).
//
// FAIL CLOSED. Origin::Derived is the ZERO value, deliberately -- SS 3
// decision 4. A byte zeroed by a partial write therefore reads as the
// restrictive value, so the failure it produces is a bundle wrongly withheld
// rather than one wrongly published (docs/design.md rule 15).

#pragma once

#include "core/Error.h"
#include "umap/Rooms.h"
#include "unav/Graphs.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace uta::ubundle {

/// The only version this reader accepts. SS 4.3 checks it for EQUALITY, not
/// as a lower bound: there is no such thing as a later version's file this
/// reader should tolerate, so a mismatch is UnsupportedVersion before the
/// section table is read.
///
/// 8 since UTA-0112 added the LPRB section -- that item's SS 4.2. 7 came with
/// UTA-0111's COLL section, its SS 4.2, 6 with
/// UTA-0119's MOVR section, its SS 4.2, 5 with UTA-0110's PLAC and LITE
/// sections, its SS 4.4, 4 with UTA-0109's GEOM section, its SS 4.2, 3 with
/// UTA-0011's MATS section, its SS 4.10, and 2 with UTA-0052's TEXS section,
/// its SS 4.7. Nothing else about the framing moved: the header is still
/// sixteen bytes and the descriptor twenty-four.
/// No .utab exists that this orphans, 0.1.0 not having been cut.
/// 9 since UTA-0040 SS 4.1 gave each MATS record a parallax depth byte.
/// 10 since UTA-0162 SS 4.1 gave each LITE record its strip fields.
/// 11 since UTA-0156 SS 4.1 added ZONE, and SS 4.2 gave each vertex its zone.
/// 12 since UTA-0015 SS 4.1 gave each ZONE entry its fog flag.
/// 13 since UTA-0156 SS 4.5 gave each LITE record its level brightness.
/// 14 since UTA-0164 SS 4.1 added AOCC.
/// 15 since UTA-0263 SS 4.2 gave each MATS record its flame look, and SS 4.3
/// added FLAM.
/// 16 since UTA-0105 SS 4.2 gave each MATS record its liquid look.
/// 17 since UTA-0269 gave each GEOM batch its pan rate (UTA-0109 SS 4.2).
/// 18 since UTA-0276 gave each ZONE entry its pan speeds (UTA-0156 SS 4.1).
/// 19 since UTA-0215 gave each ZONE entry its water flag and view tint.
/// 20 since UTA-0270 gave each MATS liquid look its MoveIce byte.
/// 21 since UTA-0286 gave each MATS record its fire look.
/// 22 since UTA-0277 SS 4.1 gave each MATS record its tile kind.
/// 23 since UTA-0326 SS 4.2 added SMSK.
/// 24 since UTA-0256 SS 4.2 added LAMP and LPRB's added-lamps cubes.
/// 25 since UTA-0338 SS 4.2 added SUN and LPRB's sun visibility.
/// 26 since UTA-0256 SS 4.7 (UTA-0308) gave each LAMP record its restores
/// flag and LPRB its switched-off cubes.
/// 27 since UTA-0350 SS 4.3 added PSKY.
/// 28 since UTA-0349 added BAKR.
/// 29 since UTA-0055 SS 4.4 gave each GEOM vertex its sway kind, weight and cell.
/// 30 since UTA-0387 gave LPRB each probe's sky visibility.
/// 31 since UTA-0391 gave PSKY its haze start.
/// 32 since UTA-0397 gave LPRB each probe's reach.
/// 33 since UTA-0439 gave each MOVR shape its still byte.
/// 34 since UTA-0272 gave each MATS material its pane byte.
/// 35 since UTA-0293 added VEGE, the grass.
/// 36 since UTA-0341 added PROP, the props a map places as models.
/// 37 since UTA-0478 added SNDS and the Sounds kind.
/// 38 since UTA-0493 SS 4.2 gave each ZONE entry its pain flag and damage.
/// 39 since UTA-0512 stored each TEXS level with its own codec and length.
/// 40 since UTA-0053 added GRAD, the map's colour grade.
/// 41 since UTA-0527 gave each PLAC class the functions it defines.
inline constexpr std::uint32_t FORMAT_VERSION = 41;

/// The header's own size, and the offset the section table begins at. There
/// is no table-offset field in the format -- SS 4.3 -- because a field whose
/// value is always 16 is a field that can be wrong.
inline constexpr std::size_t HEADER_SIZE = 16;

/// One section descriptor -- SS 4.4.
inline constexpr std::size_t SECTION_DESCRIPTOR_SIZE = 24;

/// Where a bundle's content came from -- SS 4.5, docs/design.md rule 15.
enum class Origin : std::uint8_t {
    Derived = 0,  ///< something out of somebody's UT install contributed
    Authored = 1, ///< nothing did
};

/// The most restrictive of two origins. Derived wins.
///
/// NOT a maximum and NOT a bitwise OR over the numeric values: with
/// Derived = 0 both return Authored for (Authored, Derived) -- the
/// publishable value, from an input that touched an install. INV-12.
[[nodiscard]] constexpr Origin combine(Origin a, Origin b) noexcept {
    return (a == Origin::Authored && b == Origin::Authored) ? Origin::Authored
                                                            : Origin::Derived;
}

/// What the container holds. `Character` names no sections in this version;
/// the byte is present now because adding it later would bump the format
/// version, and docs/standards/versioning-overrides.md SS Breaking surfaces
/// records what that costs -- SS 4.3. `Sounds` holds BAKR and SNDS and no
/// other section -- UTA-0478 SS 4.2.
enum class BundleKind : std::uint8_t { Map = 0, Character = 1, Sounds = 2 };

struct BundleHeader {
    std::uint32_t formatVersion = FORMAT_VERSION;
    Origin origin = Origin::Derived;
    BundleKind kind = BundleKind::Map;
};

/// Which block format a stored texture uses -- UTA-0052 SS 4.3. A byte
/// outside this set is MalformedData and is never defaulted (that item's
/// INV-3).
enum class BlockFormat : std::uint8_t { BC4 = 0, BC5 = 1, BC7 = 2 };

/// The largest edge a stored texture may have, in texels -- UTA-0052 SS 4.3:
/// width and height are powers of two up to this. Here, beside
/// MAX_UPSCALE_FACTOR and for its reason: `read` refuses above it, and every
/// umat and ubake check uses this one copy so nothing writes what it refuses.
inline constexpr std::uint32_t MAX_TEXTURE_EDGE = 8192;

/// The largest upscale a stored texture may record -- UTA-0052 SS 4.3.
///
/// HERE rather than in umat, because that item's INV-2 is a DECODE-TIME rule:
/// `read` refuses a texture whose stored ratio exceeds it, and ubundle may not
/// depend on umat (UTA-0052's INV-12 runs umat -> ubundle and never back).
/// umat re-uses this constant rather than declaring a second one, or the
/// writer and the reader drift and umat produces bundles its own reader
/// refuses.
inline constexpr std::uint32_t MAX_UPSCALE_FACTOR = 4;

/// Bytes one 4x4 block occupies in `format`.
[[nodiscard]] constexpr std::size_t bytesPerBlock(BlockFormat format) noexcept {
    return format == BlockFormat::BC4 ? 8u : 16u;
}

/// One block-compressed texture and its mip chain -- UTA-0052 SS 4.3.
///
/// SCOPE: every field here is LAYOUT. `blocks` is opaque to this library --
/// it is validated for LENGTH against the fields above it (UTA-0052's INV-1)
/// and never read. What a texel means is umat's, and umat is build-time only,
/// so nothing here may reach it (INV-10).
struct CompressedTexture {
    std::string name;
    BlockFormat format = BlockFormat::BC7;
    std::uint16_t width = 0;
    std::uint16_t height = 0;
    /// The dimensions of the image handed to umat::compress -- after any
    /// resample, before any upscale. Stored because nothing else in the
    /// bundle records them, so without them the cap is not auditable after a
    /// bake. The applied factor is `width / sourceWidth`, DERIVED and never
    /// stored: a stored copy is a field that can disagree with the two it
    /// comes from.
    std::uint16_t sourceWidth = 0;
    std::uint16_t sourceHeight = 0;
    std::uint8_t mipCount = 1;
    std::vector<std::byte> blocks;
};

/// The bytes `blocks` must hold for the fields beside it -- UTA-0052 SS 4.3.
///
/// Levels are consecutive halvings floored at one, so level l measures
/// max(1, width >> l) by max(1, height >> l), and each contributes
/// ceil(w/4) * ceil(h/4) * bytesPerBlock(format).
///
/// Zero for a combination the format does not permit, which UTA-0052's INV-2
/// refuses first. A caller must not read a zero as "no bytes required".
[[nodiscard]] std::uint64_t expectedBlockBytes(const CompressedTexture& texture) noexcept;

/// A flame material's colours -- UTA-0263 SS 4.2.
struct FlameLook {
    /// The palette sampled at eight evenly spaced heats, coldest first, as
    /// linear RGB. Entry 7 is the hottest. Every value finite.
    std::array<std::array<float, 3>, 8> ramp{};
};

/// Which of UT99's three liquid classes a liquid look came from -- UTA-0105
/// SS 4.2. 0 on the wire is "no look", so no kind takes it.
enum class LiquidKind : std::uint8_t { Wet = 1, Ice = 2, Wave = 3 };

/// The largest IceTexture PanningStyle, SLIDE_WavyY -- UTA-0105 SS 4.4.
inline constexpr std::uint8_t LIQUID_PANNING_MAX = 4;
/// The largest side a liquid look may state, as umat's own picture limit.
inline constexpr std::uint16_t LIQUID_SIZE_MAX = 8192;

/// A liquid material's own settings -- UTA-0105 SS 4.2. Each byte is the
/// texture's stored property, or its class's default where it stores none;
/// the shader turns them into motion, so a re-fit needs no re-bake.
struct LiquidLook {
    LiquidKind kind = LiquidKind::Wet;
    std::uint8_t amplitude = 0; ///< Wet, Wave: WaveAmp. Ice: Amplitude.
    std::uint8_t frequency = 0; ///< Wet, Wave: FX_Frequency. Ice: Frequency.
    std::uint8_t panning = 0;   ///< Ice: PanningStyle, 0 to 4. Otherwise 0.
    std::uint8_t moveIce = 0;   ///< UTA-0270: Ice: 1 where MoveIce, the glass slides; 0 the source does.
    std::array<std::uint8_t, 2> pan{128, 128}; ///< Ice: HorizPanSpeed, VertPanSpeed. Otherwise 128.
    std::array<std::uint8_t, 3> bump{};        ///< Wave: BumpMapLight, BumpMapAngle, PhongSize. Otherwise 0.
    std::array<std::uint16_t, 2> size{};       ///< the texture's own width and height, texels
    /// Wave: eight of its palette's colours at evenly spaced brightness,
    /// darkest first, as linear RGB (SS 4.3). Otherwise zero. Every value finite.
    std::array<std::array<float, 3>, 8> ramp{};

    friend bool operator==(const LiquidLook&, const LiquidLook&) = default;
};

/// UTA-0286 SS 4.2: the largest side and the most sparks a fire look may state.
inline constexpr std::uint16_t FIRE_SIZE_MAX = 1024;
inline constexpr std::uint16_t FIRE_SPARKS_MAX = 4096;

/// One stored spark, as `ufire::Spark` and `upkg::Spark` hold it. ubundle keeps
/// its own type so its link list stays uta_core, uta_umap and uta_unav
/// (UTA-0008 INV-10). A field added here goes in all three.
struct FireSpark {
    std::uint8_t type = 0;
    std::uint8_t heat = 0;
    std::uint8_t x = 0;
    std::uint8_t y = 0;
    std::uint8_t byteA = 0;
    std::uint8_t byteB = 0;
    std::uint8_t byteC = 0;
    std::uint8_t byteD = 0;

    friend bool operator==(const FireSpark&, const FireSpark&) = default;
};

/// A non-flame FireTexture's own values -- UTA-0286 SS 4.2. The renderer runs
/// UT99's animation from them, so the picture moves.
struct FireLook {
    std::array<std::uint16_t, 2> size{}; ///< the texture's own width and height, texels
    std::uint8_t renderHeat = 0;
    std::uint8_t rising = 0;             ///< 0 or 1
    std::uint8_t masked = 0;             ///< 1: heat 0 is see-through, as the material's variant
    std::int32_t sparksLimit = 0;
    float maxFrameRate = 0;              ///< as stored; finite, 0 or more
    std::array<std::array<std::uint8_t, 3>, 256> palette{}; ///< sRGB bytes, index = heat
    std::vector<FireSpark> sparks;       ///< in stored order

    friend bool operator==(const FireLook&, const FireLook&) = default;
};

/// How a material's picture repeats across a surface -- UTA-0277 SS 4.1. A
/// byte past Unsure is refused, as the liquid byte past Wave is.
enum class TileKind : std::uint8_t {
    Fixed = 0,   ///< drawn as UT99 tiles it: judged structured, flat or excluded
    Shuffle = 1, ///< each repeat drawn at a hashed offset, blended across seams
    Unsure = 2,  ///< drawn as Fixed; listed in the bake report for the user
};

/// One material's own values -- UTA-0011 SS 4.10. Its maps are the TEXS
/// entries named `<id>:<map>`.
///
/// SCOPE: `id` is opaque here, as a texture's blocks are. This library does
/// not check that a record has maps: a section never reads another's meaning,
/// and the baker guarantees the pairing (UTA-0011 INV-17).
struct MaterialRecord {
    std::string id;
    bool metallic = false;
    /// UTA-0040 SS 4.1: how deep the height map's full range reaches below the
    /// surface, in texels of the material's base level. 0: no parallax.
    std::uint8_t parallaxDepth = 0;
    /// UTA-0263 SS 4.2: set when the bake judged this material a flame.
    std::optional<FlameLook> flame;
    /// UTA-0105 SS 4.2: set for a WetTexture, IceTexture or WaveTexture.
    std::optional<LiquidLook> liquid;
    /// UTA-0286 SS 4.2: set for a FireTexture that is not a flame.
    std::optional<FireLook> fire;
    /// UTA-0277 SS 4.1: the bake's judgement of whether its repeats may move.
    TileKind tileKind = TileKind::Fixed;
    /// UTA-0277 SS 4.5: the picture's content hash, which the player's answers
    /// are keyed on. All zero where no answer may apply -- SS 4.2 step 1's
    /// exclusions -- so applyTileAnswers leaves that material as baked.
    std::array<std::byte, 32> tileHash{};
    /// UTA-0272: the bake judged this a glass pane by its texture's name. The
    /// renderer reflects it only where it is drawn translucent.
    bool pane = false;
};

/// How a vertex may move -- UTA-0055 SS 4.1. A byte past Water is refused,
/// as the liquid byte past Wave is.
enum class SwayKind : std::uint8_t { None = 0, Cloth = 1, Water = 2 };

/// One corner of a triangle -- UTA-0109 SS 4.2.
struct GeometryVertex {
    std::array<float, 3> position{}; ///< UT99's own coordinates and units
    std::array<float, 3> normal{};   ///< its surface's normal, as the file stores it
    float u = 0;                     ///< 1.0 is one repeat of the texture
    float v = 0;
    std::uint8_t zone = 0;                  ///< an index into ZONE -- UTA-0156 SS 4.2
    SwayKind sway = SwayKind::None;         ///< UTA-0055 SS 4.4
    std::uint8_t swayWeight = 0;            ///< UTA-0055 SS 4.3: 0 pinned .. 255 free; 0 where sway is None
    /// UTA-0055 SS 4.4: the spacing it was cut at divided by 16: 1, 2, 4, 8 or
    /// 16; 0 where sway is None. The shader drops waves too short for it.
    std::uint8_t swayCell = 0;
};

/// A run of triangles wearing one material under one set of flags.
///
/// SCOPE: `material` is opaque here, as a MATS id is. This library does not
/// check that it names a MATS record; the baker guarantees it (UTA-0109
/// INV-10).
struct GeometryBatch {
    std::string material;         ///< a MATS id, or empty for none
    std::uint32_t polyFlags = 0;  ///< UT99's PolyFlags, verbatim
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0; ///< three per triangle
    std::array<float, 2> panRate{}; ///< UTA-0269: repeats a second along u and v at a zone speed of 1; finite
};

/// The level's drawable surfaces as triangles -- UTA-0109 SS 4.2.
struct Geometry {
    std::vector<GeometryVertex> vertices;
    std::vector<std::uint32_t> indices;
    /// Strictly ascending by `material` bytewise, then `polyFlags`, then
    /// `panRate` (UTA-0269), and tiling
    /// `indices` from its first element to its last.
    std::vector<GeometryBatch> batches;
};

/// How a property value is stored -- UTA-0110 SS 4.3.
enum class ValueKind : std::uint8_t {
    Byte = 0, Int = 1, Bool = 2, Float = 3, Object = 4, Class = 5,
    Name = 6, String = 7, Vector = 8, Rotator = 9, Raw = 10,
};

/// A value upkg carries through undecoded: a struct, an array, a map.
///
/// `bytes` are copied as read. An object or name index inside them stays
/// relative to the package it came from and is not rewritten -- UTA-0110
/// SS 4.3. `type` is upkg::PropertyType's value, 1 to 15, stated here as a
/// range because this library may not include upkg (INV-10).
struct RawValue {
    std::uint8_t type = 0;
    std::string structName; ///< empty unless type is Struct
    std::vector<std::byte> bytes;
};

/// One property as a bundle stores it -- UTA-0110 SS 4.3.
///
/// `value` holds the alternative `kind` names; `write` refuses one that does
/// not. An Object or Class value is the folded path of what it names, empty
/// for null; a Name value is the name as spelled.
struct PropertyRecord {
    std::string name; ///< as spelled where it was read
    std::uint32_t arrayIndex = 0;
    ValueKind kind = ValueKind::Byte;
    std::variant<std::uint8_t, std::int32_t, bool, float, std::string,
                 std::array<float, 3>, std::array<std::int32_t, 3>, RawValue>
        value;
};

/// Why a class's ancestry walk stopped -- UTA-0110 SS 4.4. upkg has its own
/// enum of these names, which this library may not reach (INV-10).
enum class AncestryEnd : std::uint8_t { Root = 0, PackageMissing = 1, ClassMissing = 2 };

/// One class the level's actors belong to -- UTA-0110 SS 4.4.
struct ActorClass {
    std::string path;                     ///< "<package>.<class>", folded -- its identity
    bool resolved = false;                ///< the class itself was found
    std::vector<std::string> ancestry;    ///< its parents' paths, nearest first
    AncestryEnd end = AncestryEnd::Root;
    std::string missing;                  ///< empty exactly when `end` is Root
    std::vector<PropertyRecord> defaults; ///< effective, merged up the chain
    /// The functions the class itself defines, outside its states: folded,
    /// strictly ascending bytewise; empty when it did not resolve. Its
    /// parents' are not repeated here (UTA-0527).
    std::vector<std::string> functions;
};

/// Whether `actorClass` is the class `path` (folded) or has it in its
/// ancestry. It does not ask whether the class resolved: a caller that needs
/// that tests `resolved` as well.
[[nodiscard]] inline bool isOrDescendsFrom(const ActorClass& actorClass, std::string_view path) {
    if (actorClass.path == path) return true;
    for (const std::string& parent : actorClass.ancestry)
        if (parent == path) return true;
    return false;
}

/// One placed actor.
struct ActorPlacement {
    std::uint32_t exportIndex = 0;          ///< its slot in the map's export table
    std::string path;                       ///< its own object path
    std::uint32_t classIndex = 0;           ///< into Placements::classes
    std::vector<PropertyRecord> properties; ///< its own list, in file order
};

/// SCOPE: `classIndex` is checked against `classes`, and nothing here reads
/// what a property means.
struct Placements {
    std::vector<ActorClass> classes;    ///< strictly ascending by path, bytewise
    std::vector<ActorPlacement> actors; ///< strictly ascending by exportIndex
};

/// The placed actor at `exportIndex`, or nullptr where none is.
[[nodiscard]] const ActorPlacement* placementAt(const Placements& placements, std::uint32_t exportIndex) noexcept;

/// The actor's own value of property `name` (folded) at array index 0 and of
/// `kind`, else its class's default; nullptr where neither sets it. Neither
/// is Actor.uc's own default, which the bake keeps only for a class it read.
[[nodiscard]] const PropertyRecord* resolvedProperty(std::string_view name, ValueKind kind,
                                                     const ActorPlacement& actor, const ActorClass& actorClass);

/// One light, its fields resolved from the actor and its class -- UTA-0110
/// SS 4.6. The bytes are UT99's own numbers and are not range-checked: a value
/// past the last light type is the renderer's to handle, as an unknown surface
/// flag is. This library does not check that a light has a placement; the
/// baker guarantees it (UTA-0110 INV-9).
///
/// The strip fields are UTA-0162 SS 4.1's: a row of identical lights along one
/// fixture is lit as one segment, carried by its lowest-numbered light. This
/// library does not check that a leader's row exists; the baker guarantees it.
///
/// `levelBrightness` is UTA-0156 SS 4.5's: the level's LevelInfo.Brightness,
/// which UT99 multiplies every light's colour by. Finite and not negative.
inline constexpr std::uint8_t STRIP_NONE = 0;     ///< an ordinary point light
inline constexpr std::uint8_t STRIP_LEADER = 1;   ///< carries its row's segment
inline constexpr std::uint8_t STRIP_ABSORBED = 2; ///< lit by its row's leader

struct Light {
    std::uint32_t exportIndex = 0;
    std::array<float, 3> location{};
    std::array<std::int32_t, 3> rotation{}; ///< pitch, yaw, roll
    std::uint8_t type = 0, effect = 0, brightness = 0, hue = 0, saturation = 0,
                 radius = 0, period = 0, phase = 0, cone = 0,
                 volumeBrightness = 0, volumeRadius = 0, volumeFog = 0;
    bool specialLit = false, actorShadows = false, corona = false, lensFlare = false;
    std::uint8_t strip = STRIP_NONE;
    std::array<float, 3> stripFrom{}; ///< one end of the segment; zero unless a leader
    std::array<float, 3> stripTo{};   ///< the other end; zero unless a leader
    float levelBrightness = 1;        ///< UTA-0156 SS 4.5: LevelInfo.Brightness
};

/// Whether the renderer draws `light` in its direct term and it can put light
/// on a surface: not LT_BackdropLight, not an absorbed strip light,
/// brightness not 0, and not a spot effect with cone 0 -- UTA-0326 SS 4.1.
/// The baker pairs only these lights with a polygon. A specialLit one lights
/// only PF_SpecialLit surfaces (UTA-0438 SS 4.1).
[[nodiscard]] bool litDirectly(const Light& light) noexcept;

/// The values of UT99's ELightEffect that the baker and the renderer read --
/// the 432 headers' Engine/Inc/EngineClasses.h. light.glsl keeps its own copies.
inline constexpr std::uint8_t LE_STATIC_SPOT = 8;
inline constexpr std::uint8_t LE_SPOTLIGHT = 12;
inline constexpr std::uint8_t LE_NON_INCIDENCE = 13; ///< no incidence term; falls off linearly
inline constexpr std::uint8_t LE_CYLINDER = 17;      ///< no incidence term; fades by horizontal distance

/// UT99's ELightType value for a light that lights only the sky, which the
/// baker and the renderer leave out of the direct term -- the same header.
inline constexpr std::uint8_t LT_BACKDROP_LIGHT = 6;

/// Whether `effect` is one of UT99's two spot effects.
[[nodiscard]] constexpr bool isSpotEffect(std::uint8_t effect) noexcept {
    return effect == LE_SPOTLIGHT || effect == LE_STATIC_SPOT;
}

/// `AActor::WorldLightRadius`: how far a light of `radius` reaches, in world
/// units. light.glsl's `lightRadius` is its shader twin; the two must agree,
/// or a shadow tile ends before the light's falloff does.
[[nodiscard]] constexpr double worldLightRadius(std::uint8_t radius) noexcept { return 25.0 * (radius + 1); }

/// One mover's shape, in its pivot space -- UTA-0119 SS 4.2 and SS 4.5.
///
/// `geometry` holds the brush's points with PrePivot subtracted and MainScale
/// applied. The renderer places a point q at location + postScale * (Y P R q),
/// that item's SS 4.5, so a mover moves by changing these three fields.
///
/// SCOPE: the floats are not checked; a zero postScale is the renderer's, as a
/// light's numbers are. This library does not check that a shape's
/// exportIndex has a placement; the baker guarantees it (UTA-0119 INV-3).
struct MoverShape {
    std::uint32_t exportIndex = 0;          ///< its slot in the map's export table, as PLAC's
    std::array<float, 3> location{};        ///< as placed, UT99's own units
    std::array<std::int32_t, 3> rotation{}; ///< pitch, yaw, roll; 65536 to a turn
    std::array<float, 3> postScale{1, 1, 1};
    Geometry geometry;                      ///< GEOM's shape, in pivot space
    /// UTA-0439 SS 4.1: 1 where the map can never move it, so AOCC and SMSK
    /// chart it after GEOM (SS 4.2); never above 1. Last, so that a shape
    /// built field by field needs no value for it.
    std::uint8_t still = 0;
};

/// One node of UT99's collision tree -- UTA-0111 SS 4.2. Every field is the
/// Model's own value. Which nodes are solid, and how a walk descends, are the
/// reader's, to that item's SS 4.5.
struct CollisionNode {
    std::array<float, 3> normal{};  ///< the plane's normal
    float distance = 0;             ///< the plane's W: normal . p == distance on it
    std::int32_t back = -1;         ///< iBack, UT99's child 0; -1 for none
    std::int32_t front = -1;        ///< iFront, UT99's child 1; -1 for none
    std::int32_t coplanar = -1;     ///< iPlane, the next node on this plane; -1 for none
    std::int32_t hull = -1;         ///< into CollisionTree::hulls; -1 for none
    std::uint8_t nodeFlags = 0;     ///< UT99's NodeFlags, verbatim
    std::uint32_t polyFlags = 0;    ///< its surface's PolyFlags, verbatim; 0 with no outline
    std::uint32_t firstOutline = 0; ///< into CollisionTree::outline
    std::uint32_t outlineCount = 0; ///< 0, or 3 and more
};

/// One plane bounding a hull: a node's plane, reversed where `flipped` is set.
struct HullPlane {
    std::uint32_t node = 0;
    bool flipped = false; ///< bit 30 of UT99's stored index
};

/// The region behind every one of `planes` -- UTA-0111 SS 4.5.
struct CollisionHull {
    std::vector<HullPlane> planes;
    std::array<float, 3> min{}, max{}; ///< the box UT99 stores after the run
};

/// A Model's collision tree -- UTA-0111 SS 4.2.
///
/// A walk from node 0 over back, front and coplanar reaches no node twice. A
/// node no walk reaches is kept, as UT99 keeps it, and is not solid (SS 4.5).
struct CollisionTree {
    std::vector<CollisionNode> nodes;         ///< node 0 is the root
    std::vector<std::array<float, 3>> points; ///< what outlines index
    std::vector<std::uint32_t> outline;       ///< point indices, a run per node
    std::vector<CollisionHull> hulls;
    bool outside = false;                     ///< UT99's RootOutside
};

/// One mover's tree, in its MOVR shape's pivot space -- UTA-0111 SS 4.4.
///
/// SCOPE: this library does not check that exportIndex has a MOVR shape; the
/// baker guarantees it (UTA-0111 INV-6).
struct MoverCollision {
    std::uint32_t exportIndex = 0; ///< its slot in the map's export table, as MOVR's
    CollisionTree tree;
};

/// What in a level is solid -- UTA-0111 SS 4.2. The floats are not checked,
/// as GEOM's are not.
struct Collision {
    CollisionTree level;
    std::vector<MoverCollision> movers; ///< strictly ascending by exportIndex
};

/// One light probe: a lattice point, and the light reaching it from each axis
/// -- UTA-0112 SS 4.2. Face k is gathered from rays cast toward its axis and
/// lights a surface whose normal is that axis, so -Z lights a ceiling.
struct LightProbe {
    std::array<std::int32_t, 3> cell{};         ///< x, y, z; the probe is at cell * spacing
    std::array<std::array<float, 3>, 6> cube{}; ///< linear RGB, faces +X, -X, +Y, -Y, +Z, -Z
};

/// A level's probes -- UTA-0112 SS 4.2. `spacing` is never zero, and every
/// cube value is finite and not below zero.
struct LightProbes {
    std::uint32_t spacing = 0;      ///< UT units between lattice points
    std::vector<LightProbe> probes; ///< strictly ascending by z, then y, then x
    /// UTA-0256 SS 4.2: the bounce of the added lamps alone, one cube per
    /// probe in `probes`' order -- or none, when LAMP holds no lamp. The
    /// renderer adds it to `probes` only while added lamps are on. UTA-0256
    /// SS 4.7: none, too, when LAMP holds no record that adds.
    std::vector<std::array<std::array<float, 3>, 6>> added;
    /// UTA-0256 SS 4.7: one cube per probe gathered as `probes` is but with
    /// the switched-off lights out -- or none, exactly when LAMP holds no
    /// record that restores. `probes` keeps the map's own light whole, so it
    /// is what the renderer draws while added lamps are off; while they are on,
    /// these cubes stand in for it. Bounce does not add across lights (a
    /// surface sends on its light after `shownLight`'s curve), so neither
    /// could be made from the other.
    std::vector<std::array<std::array<float, 3>, 6>> switched;
    /// UTA-0338 SS 4.2: the share of the sun each probe sees, in [0, 1], one
    /// per probe in `probes`' order -- or none, exactly when SUN is absent.
    std::vector<float> sunSeen;
    /// UTA-0387 SS 4.2: the share of directions in which each probe sees the
    /// sky, in [0, 1], one per probe in `probes`' order -- or none.
    std::vector<float> skySeen;
    /// UTA-0112 SS 4.13 (UTA-0397): how far each probe sees along each axis,
    /// +X -X +Y -Y +Z -Z, in [0, spacing], one per probe in `probes`' order --
    /// or none, and then no probe is masked.
    std::vector<std::array<float, 6>> reach;
};

/// The most entries ZONE holds: umap::ZONE_CEILING, the engine's own ceiling on
/// a level's zones -- UTA-0156 SS 4.1.
inline constexpr std::size_t ZONE_LIMIT = 64;

/// One zone's values, as its ZoneInfo, or else the level's LevelInfo, sets
/// them -- UTA-0156 SS 4.1 and UTA-0015 SS 4.1. UT99's bytes; the renderer
/// converts them.
struct Zone {
    std::uint8_t brightness = 0;
    std::uint8_t hue = 0;
    std::uint8_t saturation = 0;
    std::uint8_t fog = 0; ///< 1 where bFogZone is set; never above 1
    std::array<float, 2> panSpeed{1, 1}; ///< UTA-0276: TexUPanSpeed and TexVPanSpeed; finite
    std::uint8_t water = 0;              ///< UTA-0215: 1 where bWaterZone is set; never above 1
    std::array<float, 3> viewFog{};      ///< UTA-0215: ViewFog, display units; finite
    float viewFlash = 0;                 ///< UTA-0215: ViewFlash.X; finite
    std::uint8_t pain = 0;               ///< UTA-0493: 1 where bPainZone is set; never above 1
    std::int32_t damagePerSec = 0;       ///< UTA-0493: DamagePerSec; below 0 heals
};

/// The widest and tallest AOCC atlas, in texels -- UTA-0164 SS 4.1.
inline constexpr std::uint32_t OCCLUSION_ATLAS_LIMIT = 4096;

/// The level's baked ambient occlusion -- UTA-0164 SS 4.1. `uv` has one entry
/// per GEOM vertex, in GEOM's order; `texels` is row-major, 255 unoccluded.
struct Occlusion {
    float texelSize = 0;                  ///< UT units a texel spans; finite and positive
    std::uint32_t width = 0, height = 0;  ///< 1 to OCCLUSION_ATLAS_LIMIT each
    std::vector<std::array<float, 2>> uv; ///< 0 to 1, into the atlas
    std::vector<std::uint8_t> texels;     ///< width * height
};

/// The widest and tallest SMSK atlas, in texels -- UTA-0326 SS 4.2.
inline constexpr std::uint32_t SHADOW_MASK_ATLAS_LIMIT = 8192; // UTA-0322: at 4096 dense maps baked coarser
/// A GEOM vertex no chart covers: a surface the mask does not light.
inline constexpr std::uint32_t MASK_NO_CHART = 0xFFFFFFFF;
/// A pair's `x` and `y` when every texel of its rectangle would be 255.
inline constexpr std::uint16_t MASK_ALL_LIT = 0xFFFF;

/// One light on one polygon -- UTA-0326 SS 4.2.
struct MaskPair {
    std::uint32_t light = 0;     ///< LITE's index, or LITE's size plus a LAMP index (UTA-0256 SS 4.2)
    std::uint16_t x = 0, y = 0;  ///< the rectangle's corner in the atlas, or both MASK_ALL_LIT
    std::uint8_t moverReach = 0; ///< 1 where moving geometry can come between (SS 4.4)
    std::array<std::uint8_t, 3> reserved{}; ///< always zero
};

/// One lit polygon of GEOM -- UTA-0326 SS 4.2.
struct MaskChart {
    std::uint32_t firstPair = 0, pairCount = 0; ///< a run of ShadowMask::pairs
    std::uint16_t width = 0, height = 0;        ///< its rectangle, border included
};

/// The level's baked shadow mask -- UTA-0326 SS 4.2. A texel is the share of
/// its pair's light it sees past the level's own geometry, 255 for all of it.
struct ShadowMask {
    float texelSize = 0;                           ///< UT units a texel spans; finite and positive
    std::uint32_t width = 0, height = 0;           ///< 1 to SHADOW_MASK_ATLAS_LIMIT each
    std::vector<std::uint32_t> vertexChart;        ///< per GEOM vertex; MASK_NO_CHART where unlit
    std::vector<std::array<float, 2>> vertexTexel; ///< per GEOM vertex, in its rectangle's texels
    std::vector<MaskChart> charts;
    std::vector<MaskPair> pairs;      ///< per chart, strictly ascending by `light`
    std::vector<std::uint8_t> texels; ///< width * height, row-major
};

/// One flame the renderer draws facing the camera -- UTA-0263 SS 4.3.
struct Flame {
    std::uint32_t material = 0;      ///< an index into MATS; that record has a flame look
    std::array<float, 3> base{};     ///< the flame's foot, world units; finite
    float width = 0;                 ///< world units; finite and positive
    float height = 0;                ///< world units, up from `base`; finite and positive
    std::uint32_t seed = 0;          ///< decorrelates two flames of one material
    std::int32_t light = -1;         ///< an index into LITE, or -1 for none (SS 4.5)
};

/// A lamp the map lacks, from its recipe -- UTA-0256 SS 4.2 -- or, with
/// `restores`, one of the map's own lights the recipe switched off (SS 4.7).
/// Its light is light index LITE's size plus its own index in LAMP, which is
/// the index its SMSK pairs name and its flames are tied to. Every record that
/// adds comes before every record that restores.
struct AddedLamp {
    Light light;               ///< its template's record, moved; LITE's rules
    Geometry shape;            ///< its fitting's drawn surfaces, world space; GEOM's rules
    std::vector<Flame> flames; ///< its fitting's flames; FLAM's rules, each `light` -1
    /// SS 4.7: the map light itself, unchanged, drawn only while added lamps
    /// are off; then `shape` and `flames` are empty.
    bool restores = false;
};

/// A LITE effect no UT light has: the sun `applySun` folds in -- UTA-0338
/// SS 4.2. The light model shines it from infinitely far along its rotation.
inline constexpr std::uint8_t SUN_EFFECT = 255;

/// The map's sun, from its recipe -- UTA-0338 SS 4.2. Its light index is
/// LITE's size plus LAMP's, which its SMSK pairs name; none of those pairs
/// has `moverReach` 1. `levelBrightness` is the level's, as every LITE
/// record carries it (UTA-0156 SS 4.5), so a map with no light still has it.
struct Sun {
    std::int32_t yaw = 0;   ///< compass direction it stands in; 65536 to a turn
    std::int32_t pitch = 0; ///< height above the horizon, in (0, 16384]
    std::uint8_t hue = 0, saturation = 0;
    std::uint8_t brightness = 0; ///< never 0
    float levelBrightness = 1;   ///< finite and not negative
};

/// The sun as a LITE record: SUN_EFFECT, steady, and turned the way its light
/// travels, `(-pitch, yaw + 32768, 0)` -- UTA-0338 SS 4.2. The baker lights
/// with it and `applySun` appends it, so the two cannot disagree.
[[nodiscard]] Light lightOfSun(const Sun& sun) noexcept;

/// The map's own colour grade, from its recipe -- UTA-0053. Each a factor on
/// the picture's own, 1 for no change; a map without one draws the look
/// every other map shares.
struct Grade {
    float contrast = 1;   ///< in [0.5, 2]
    float saturation = 1; ///< in [0, 2]
    float warmth = 0;     ///< in [-1, 1]: cold to warm
};

/// The sky a map only painted on its walls, opened -- UTA-0350 SS 4.3. Each
/// component is finite and in [0, 1].
struct PaintedSky {
    std::array<float, 3> top{};     ///< linear RGB straight up
    std::array<float, 3> horizon{}; ///< linear RGB at the horizon
    float clouds = 0;               ///< the share of the dome they cover
    /// UTA-0391: where the outdoor haze starts, as a share of the outdoor
    /// extent, in [0.1, 0.9]; 0.1 is every other map's.
    float hazeStart = 0.1f;
};

/// The most clumps one map's VEGE holds -- UTA-0293 SS 4.3. Past it the baker
/// writes no VEGE.
inline constexpr std::uint32_t GRASS_CLUMP_LIMIT = 1U << 20;

/// One clump of grass on a floor -- UTA-0293 SS 4.3. The renderer grows it
/// into blades and lights it from the shadow-mask texel the floor has there.
struct GrassClump {
    std::array<float, 3> base{};     ///< its foot on the floor, world units; finite
    std::uint32_t material = 0;      ///< the floor's material, an index into MATS
    std::array<float, 2> uv{};       ///< the floor's texture coordinate at `base`
    std::uint32_t maskChart = MASK_NO_CHART; ///< an index into SMSK's charts, or MASK_NO_CHART
    std::array<float, 2> maskTexel{}; ///< in that chart's rectangle, as ShadowMask::vertexTexel
    std::uint32_t seed = 0;          ///< shapes its blades; High draws the even ones (SS 4.6)
};

/// A square of the level's plan holding a run of clumps -- UTA-0293 SS 4.3.
/// The renderer culls by cell.
struct GrassCell {
    std::uint32_t firstClump = 0, clumpCount = 0; ///< a run of Grass::clumps
    std::array<float, 3> low{}, high{};           ///< the run's bounds, blades included
};

/// One baked sound -- UTA-0478 SS 4.1.
struct BakedSound {
    std::string path;             ///< folded "package.group.name", as PLAC spells a reference
    std::vector<std::byte> data;  ///< the Sound export's payload, verbatim; never empty
};

/// The most sounds SNDS holds -- UTA-0478 SS 4.1.
inline constexpr std::size_t SOUND_LIMIT = 4096;

/// The grass a bake planted -- UTA-0293 SS 4.3. Absent from a map with none.
struct Grass {
    std::vector<GrassClump> clumps; ///< at most GRASS_CLUMP_LIMIT, in cell order
    std::vector<GrassCell> cells;
};

/// The zone of the room `umap::roomAt` finds at `location`, or 0 where it finds
/// none or the zone is not below `zoneCount` -- UTA-0156 SS 4.3's mover rule,
/// here so the renderer can find the camera's zone too (UTA-0015 SS 4.1).
[[nodiscard]] std::uint8_t zoneAt(const umap::RoomMap& rooms, const std::array<float, 3>& location,
                                  std::size_t zoneCount);

/// A bundle's contents.
///
/// A section absent from the file is an empty optional, which is DISTINCT
/// from a present but empty one -- SS 4.4. An empty NavGraph says the level
/// was examined and had no navigation points; an absent NAVG says nothing.
struct Bundle {
    BundleHeader header;
    /// UTA-0349: the version of the baker that wrote this bundle, as ubake's
    /// bakerVersion() spells it -- the one place a bundle says which baker
    /// made it, so the launcher keeps a current bake it holds no record of.
    /// Absent from a bundle no baker wrote. 1 to MAX_BAKER_LENGTH printable
    /// ASCII characters.
    std::optional<std::string> baker;
    std::optional<umap::RoomMap> rooms;
    std::optional<unav::NavGraph> nav;
    std::optional<unav::WiringGraph> wiring;
    std::optional<std::vector<CompressedTexture>> textures;
    /// In strictly ascending bytewise `id` order -- UTA-0011 SS 4.10.
    std::optional<std::vector<MaterialRecord>> materials;
    /// UTA-0109 SS 4.2.
    std::optional<Geometry> geometry;
    /// UTA-0110 SS 4.4.
    std::optional<Placements> placements;
    /// Strictly ascending by exportIndex -- UTA-0110 SS 4.4.
    std::optional<std::vector<Light>> lights;
    /// Strictly ascending by exportIndex -- UTA-0119 SS 4.2.
    std::optional<std::vector<MoverShape>> movers;
    /// UTA-0111 SS 4.2.
    std::optional<Collision> collision;
    /// UTA-0112 SS 4.2.
    std::optional<LightProbes> lightProbes;
    /// Index i is the source Model's zone i -- UTA-0156 SS 4.1.
    std::optional<std::vector<Zone>> zones;
    /// One uv per GEOM vertex -- UTA-0164 SS 4.1.
    std::optional<Occlusion> occlusion;
    /// UTA-0263 SS 4.3.
    std::optional<std::vector<Flame>> flames;
    /// One chart and texel per GEOM vertex -- UTA-0326 SS 4.2.
    std::optional<ShadowMask> shadowMask;
    /// The recipe's added lamps -- UTA-0256 SS 4.2. Absent when it adds none.
    std::optional<std::vector<AddedLamp>> lamps;
    /// The recipe's sun -- UTA-0338 SS 4.2. Absent when it declares none.
    std::optional<Sun> sun;
    /// The recipe's painted sky -- UTA-0350 SS 4.3. Absent when it declares none.
    std::optional<PaintedSky> paintedSky;
    /// The bake's grass -- UTA-0293 SS 4.3. Absent from a map with none.
    std::optional<Grass> grass;
    /// The recipe's colour grade -- UTA-0053. Absent when it gives none.
    std::optional<Grade> grade;
    /// UTA-0341 SS 4.5: every prop the map places as a model, in world space,
    /// under GEOM's rules. Absent from a map with none.
    std::optional<Geometry> props;
    /// UTA-0478 SS 4.1: the sounds the map's actors name, or the weapon set's
    /// in a Sounds bundle. Absent from a bundle with none.
    std::optional<std::vector<BakedSound>> sounds;
};

/// UTA-0256 SS 4.4 and SS 4.8: folds LAMP into the sections the renderer
/// already draws, so it needs no lamp code of its own, and empties LAMP and
/// LPRB's added and switched cubes. With `on`, each adding record's light joins
/// LITE at LITE's size plus its index -- the index its SMSK pairs name -- its
/// flames join FLAM tied to it, its shape joins MOVR as a mover standing still
/// where it was baked, and the added cubes join the probes'; the restoring
/// records go with their pairs. Without, the adding records go with their
/// pairs, and each restoring light joins LITE in order, its pairs renamed to
/// its new index; the probes are kept. With `on` and a restoring record, the
/// switched cubes replace the probes' before the added cubes join. Either way the sun's
/// pairs are renamed to LITE's new size (UTA-0338 SS 4.2). The result is for
/// drawing only: LITE and MOVR no longer keep their write order.
void applyAddedLamps(Bundle& bundle, bool on);

/// UTA-0439 SS 4.2: how many vertex entries AOCC and SMSK hold -- GEOM's
/// vertices, then each still mover's, in MOVR order.
[[nodiscard]] std::size_t chartedVertexCount(const Bundle& bundle) noexcept;

/// UTA-0338 SS 4.2: appends the sun to LITE as `lightOfSun` makes it, and
/// empties SUN; nothing else changes, and a bundle with no sun is untouched.
/// Runs after `applyAddedLamps`, so the sun's index is LITE's last, which is
/// what its SMSK pairs name. LPRB's `sunSeen` stays for the renderer.
void applySun(Bundle& bundle);

/// UTA-0341 SS 4.6: appends PROP to MOVR as one shape standing still at the
/// origin, as applyAddedLamps appends a lamp's, and empties PROP; a bundle
/// with no PROP is untouched. The result is for drawing only.
void applyProps(Bundle& bundle);

/// The exportIndex applyProps gives PROP's shape: no export's.
inline constexpr std::uint32_t PROPS_EXPORT = 0xFFFFFFFFu;

/// Decode a whole bundle.
///
/// Total: every input returns. Never throws, never reads outside `bytes`,
/// and never sizes an allocation from a count the file supplied before that
/// count has been checked against the bytes remaining in its own section
/// (INV-1, INV-2). A successful result satisfies every structural rule
/// SS 4.9 lists (INV-3).
[[nodiscard]] Result<Bundle> read(std::span<const std::byte> bytes);

/// Encode a bundle. Sections are emitted in the fixed order BAKR, ROOM, NAVG,
/// WIRG, TEXS, MATS, GEOM, PLAC, LITE, MOVR, COLL, LPRB, ZONE, AOCC, FLAM, SMSK, LAMP, SUN, PSKY, omitting absent ones
/// (BAKR first so readBaker finds it in the file's first bytes), and the output is byte-identical for equal
/// inputs on every compiler (INV-7, INV-8) -- docs/design.md SS Close calls
/// names a bundle by the hash of its own contents.
///
/// A bundle whose structures violate SS 4.9 is refused with InvalidArgument
/// rather than written, so a bad bundle cannot be produced here and then
/// blamed on the reader.
[[nodiscard]] Result<std::vector<std::byte>> write(const Bundle& bundle);

/// The header alone, from the first 16 bytes -- UTA-0013's entry point.
///
/// It validates the header's OWN fields and nothing else: magic,
/// formatVersion, origin, kind and reserved. It does NOT apply SS 4.4's
/// sectionCount bound, and must not -- that rule needs the file's total size,
/// which a caller holding sixteen bytes does not have. A readHeader that
/// applied it would refuse every valid bundle, and under SS 4.5's fail-closed
/// rule every refusal reads as "not authored", so the quarantine guard would
/// block every push of an authored bundle while looking like it was working.
[[nodiscard]] Result<BundleHeader> readHeader(std::span<const std::byte> bytes);

/// The longest baker version BAKR holds -- UTA-0349.
inline constexpr std::size_t MAX_BAKER_LENGTH = 64;

/// How many of a bundle's first bytes readBaker needs: the header, a table
/// of every section this version defines, and the longest BAKR. A file
/// shorter than this is passed whole.
inline constexpr std::size_t BAKER_PREFIX_SIZE = 1024;

/// UTA-0349: the BAKR section's baker version, from a bundle's first bytes
/// -- the whole file or its first BAKER_PREFIX_SIZE, whichever is shorter --
/// without reading the rest. Nothing when the bundle carries no BAKR. The
/// header and every descriptor in `prefix` are checked as `read` checks
/// them; the sections themselves are not, so a bundle this answers for may
/// still be one `read` refuses.
[[nodiscard]] Result<std::optional<std::string>> readBaker(std::span<const std::byte> prefix);

} // namespace uta::ubundle
