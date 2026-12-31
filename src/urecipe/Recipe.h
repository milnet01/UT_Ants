// urecipe: the recipe format, read and write --
// docs/specs/UTA-0113-recipe-format.md SS 4.1, SS 4.2 and SS 4.4.
//
// A recipe is a hand-written text file of our own changes to somebody else's
// map, and the one thing this project distributes that describes one
// (ADR-0003). Version 1 holds only what the baker reads -- per-texture
// material settings -- and a friendly name. Version 2 adds lamps the map lacks
// (docs/specs/UTA-0256-added-lamps.md SS 4.1); version 3 a sun
// (docs/specs/UTA-0338-baked-sun.md SS 4.1); version 4 the map's own lights
// switched off, and lamps with no fitting (UTA-0256 SS 4.6); version 5 a sky
// the map only paints on its walls (docs/specs/UTA-0350-painted-skies.md
// SS 4.1); version 6 a lamp's mesh fitting (UTA-0256 SS 4.1); version 7 a
// sky's haze (UTA-0391); version 8 a brush hidden and its opening covered
// (docs/specs/UTA-0109-map-geometry.md SS 4.6, UTA-0396); version 9 the
// map's colour grade (UTA-0053); version 10 a material's replacement picture
// turned off (docs/specs/UTA-0181-replacement-folder.md SS 4.6); version 11
// mist at the map's open edge (UTA-0313); version 12 shapes the map lacks,
// built of beams (UTA-0331); version 13 sails among them, and a brush hidden
// with nothing drawn over it (UTA-0721); version 14 a Wet texture's acid
// setting (UTA-0686); version 15 a lamp housing switched off (UTA-0157).
//
// CROSSES THE SEAM. docs/design.md rule 3 makes urecipe a vocabulary the
// runtime reads too, so it links uta_core and nothing else: no package reader,
// and no umat, whose CuratedOverride a MaterialAssignment's fields mirror,
// `upscale`, `replacement`, `acid` and `housing` aside. ubake makes the one from the other.
//
// STRICT. An unknown section or key, a repeat, a value out of range or a
// malformed line refuses the whole recipe, naming its line (SS 4.2): a
// misspelt key that changed nothing in silence would leave its author unable
// to see why.
//
// THE TRUST BOUNDARY. A recipe comes from other people. parse reads it as text
// only, opens no path it names and bounds every value.

#pragma once

#include "core/Error.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace uta::urecipe {

inline constexpr std::uint32_t RECIPE_VERSION = 15;
/// The most `[lamp]` sections one recipe holds -- UTA-0256 SS 4.1.
inline constexpr std::size_t LAMP_LIMIT = 64;
/// UTA-0699: the most brushes one lamp's `fitting` names, and the most lights
/// `[switch-off]` names.
inline constexpr std::size_t FITTING_LIMIT = 256;
inline constexpr std::size_t SWITCH_OFF_LIMIT = 1024;

/// One texture's assignment: any subset of UTA-0010's override fields, and
/// the upscale factor UTA-0010 SS 4.5 sets directly. Declared in SS 4.2's key
/// order, which `write` and `bakeDigest` both follow.
struct MaterialAssignment {
    std::string texture; ///< `<package>.<path>`, lower-cased, no `#masked`
    std::optional<bool> metallic;
    std::optional<bool> emissive;
    std::optional<std::uint8_t> baseRoughness;
    std::optional<std::uint8_t> emissiveThreshold;
    std::optional<std::uint8_t> parallaxDepth;
    std::optional<std::uint32_t> upscale; ///< 1, 2 or 4
    /// UTA-0181 SS 4.6: false keeps the original picture where the player's
    /// replacement folder holds one; version 10.
    std::optional<bool> replacement;
    /// UTA-0686: whether a WetTexture is drawn as acid; version 14.
    std::optional<bool> acid;
    /// UTA-0157: false leaves lamps painted on this texture flat; version 15.
    std::optional<bool> housing;

    friend bool operator==(const MaterialAssignment&, const MaterialAssignment&) = default;
};

/// A lamp the map lacks: a copy of one of its lights and of the brushes of
/// that light's fitting, moved -- UTA-0256 SS 4.1 and SS 4.3.
struct AddedLamp {
    std::string name;                 ///< 1 to 32 of a-z, 0-9 and -
    std::string light;                ///< the map's Light actor it copies, as named in the map
    std::vector<std::string> fitting; ///< brush actors whose surfaces it copies, each once; empty from version 4
    std::array<float, 3> at{};        ///< where the copy's light stands; finite
    std::uint32_t yaw = 0;            ///< the turn about the light, 65536 to a turn; below 65536
    std::string mesh;                 ///< a mesh decoration of the map it wears; empty for none; version 6

    friend bool operator==(const AddedLamp&, const AddedLamp&) = default;
};

/// The map's sun, standing infinitely far off -- UTA-0338 SS 4.1. UT's own
/// units: a turn is 65536, and the colour is a LightHue, LightSaturation and
/// LightBrightness.
struct Sun {
    std::uint32_t yaw = 0;   ///< compass direction it stands in; below 65536
    std::uint32_t pitch = 0; ///< height above the horizon, in (0, 16384]
    std::uint8_t hue = 0;
    std::uint8_t saturation = 0;
    std::uint8_t brightness = 0; ///< 1 to 255

    friend bool operator==(const Sun&, const Sun&) = default;
};

/// The most textures one `[sky]` names -- UTA-0350 SS 4.1.
inline constexpr std::size_t SKY_TEXTURE_LIMIT = 8;
/// UTA-0391: a `[sky]`'s `haze` when it gives none, and its bounds.
inline constexpr std::uint8_t SKY_HAZE_DEFAULT = 10;
inline constexpr std::uint8_t SKY_HAZE_MIN = 10;
inline constexpr std::uint8_t SKY_HAZE_MAX = 90;

/// A sky the map only paints on its walls, opened -- UTA-0350 SS 4.1. The
/// surfaces wearing `textures` become sky; the rest is how it looks.
struct Sky {
    std::vector<std::string> textures; ///< as MaterialAssignment::texture; sorted, each once, 1 to 8
    std::array<std::uint8_t, 3> top{0x3a, 0x78, 0xc8};     ///< sRGB, overhead
    std::array<std::uint8_t, 3> horizon{0xb4, 0xd4, 0xee}; ///< sRGB, at the horizon
    std::uint8_t clouds = 20;                              ///< percent of the sky covered, 0 to 100
    /// UTA-0391: where the outdoor haze starts, in percent of the outdoor
    /// extent, 10 to 90; version 7. The default is the haze every map has.
    std::uint8_t haze = SKY_HAZE_DEFAULT;

    friend bool operator==(const Sky&, const Sky&) = default;
};

/// The most `[hide]` sections one recipe holds -- UTA-0109 SS 4.6.
inline constexpr std::size_t HIDE_LIMIT = 64;

/// A brush of the map not drawn, and the hole it leaves in another surface's
/// plane drawn as that surface -- UTA-0109 SS 4.6 (UTA-0396).
struct HiddenBrush {
    std::string name;          ///< as AddedLamp::name
    std::string brush;         ///< the brush actor whose surfaces are not drawn, as named in the map
    /// The brush actor of the surface drawn over the opening; empty, from
    /// version 13, where the brush stood free and left none (UTA-0721).
    std::string coverBrush;
    std::uint32_t coverPolygon = 0; ///< that surface's polygon in its brush, from 0

    friend bool operator==(const HiddenBrush&, const HiddenBrush&) = default;
};

/// UTA-0053: a `[grade]`'s bounds.
inline constexpr std::uint8_t GRADE_CONTRAST_MIN = 50;
inline constexpr std::uint8_t GRADE_CONTRAST_MAX = 200;
inline constexpr std::uint8_t GRADE_SATURATION_MAX = 200;
inline constexpr int GRADE_WARMTH_LIMIT = 100;

/// The map's own colour grade, in place of the look every other map shares
/// -- UTA-0053. Each key a `[grade]` leaves out changes nothing.
struct Grade {
    std::uint8_t contrast = 100;   ///< percent of the picture's own, 50 to 200
    std::uint8_t saturation = 100; ///< percent of the picture's own, 0 to 200
    std::int8_t warmth = 0;        ///< -100 (cold) to 100 (warm); 0 for none

    friend bool operator==(const Grade&, const Grade&) = default;
};

/// Drifting mist over the map's sky windows, thickest from the horizon down,
/// to hide where the map stops -- UTA-0313.
struct Mist {
    std::uint8_t strength = 100; ///< percent of what lies behind it that its thickest banks hide, 1 to 100

    friend bool operator==(const Mist&, const Mist&) = default;
};

/// What one recipe may build -- UTA-0331: [build] sections, the `place` and
/// `beam` keys in one, and the beams drawn in all, each copy counted.
inline constexpr std::size_t BUILD_LIMIT = 64;
inline constexpr std::size_t BUILD_KEY_LIMIT = 256;
inline constexpr std::size_t BUILT_BEAM_LIMIT = 4096;
inline constexpr float BEAM_WIDTH_MAX = 4096;
/// The furthest a build's coordinate lies from 0: UT99's own world edge.
inline constexpr float BUILD_REACH = 65536;
inline constexpr std::uint32_t BEAM_SIDES_MIN = 3;
inline constexpr std::uint32_t BEAM_SIDES_MAX = 16;
inline constexpr std::uint32_t BEAM_SIDES_DEFAULT = 4;

/// One straight piece of a build: a post, a rope, a barrel, a wheel. A prism
/// from one end's middle to the other's, closed at both.
struct Beam {
    std::array<float, 3> from{}, to{}; ///< about the build's own origin; at least a unit apart
    float width = 0;           ///< across its flat sides at `from`, above 0
    std::uint32_t sides = BEAM_SIDES_DEFAULT;
    float endWidth = 0;        ///< across its flat sides at `to`, above 0

    friend bool operator==(const Beam&, const Beam&) = default;
};

/// UTA-0721: the longest edge of a sail, and the sails one recipe draws in
/// all, each copy counted.
inline constexpr float SAIL_SPAN_MAX = 16384;
inline constexpr std::size_t BUILT_SAIL_LIMIT = 64;
inline constexpr float SAIL_SCALE_MAX = 64;

/// A thin sheet of cloth hung from its head, seen from both sides and moving
/// in the wind. Nothing stops on it.
struct Sail {
    /// The head's two ends, then the foot's, each under its own, about the
    /// build's own origin.
    std::array<std::array<float, 3>, 4> corners{};
    /// How far the middle of the head, of the sail and of the foot stand out
    /// from the straight line between their edges. Above 0 is to the right of
    /// a walk from the head's first end to its second, seen from above.
    std::array<float, 3> belly{};
    float scale = 1; ///< units one texel covers, above 0

    friend bool operator==(const Sail&, const Sail&) = default;
};

/// Beams and sails wearing one texture.
struct BuildPart {
    std::string texture; ///< as MaterialAssignment::texture; the map must wear it
    std::vector<Beam> beams;
    std::vector<Sail> sails = {}; ///< version 13

    friend bool operator==(const BuildPart&, const BuildPart&) = default;
};

/// Where one copy of a build stands.
struct BuildPlace {
    std::array<float, 3> at{};
    std::uint32_t yaw = 0; ///< as AddedLamp::yaw

    friend bool operator==(const BuildPlace&, const BuildPlace&) = default;
};

/// A shape the map lacks, drawn at each of its places -- UTA-0331. Its beams
/// are solid (UTA-0688).
struct Build {
    std::string name; ///< as AddedLamp::name
    std::vector<BuildPlace> places; ///< in file order, at least one
    std::vector<BuildPart> parts;   ///< in file order; at least one beam or sail among them

    friend bool operator==(const Build&, const Build&) = default;
};

struct Recipe {
    std::string map; ///< the map file's stem, lower-cased
    std::optional<std::array<std::byte, 32>> mapDigest; ///< when set, the SHA-256 the map must have
    std::string friendlyName; ///< runtime only; never hashed
    std::vector<MaterialAssignment> materials; ///< ascending by `texture`, each once
    std::vector<AddedLamp> lamps; ///< in file order; any lamp needs `mapDigest`
    std::optional<Sun> sun;       ///< at most one; needs `mapDigest`
    /// The map's Light actors switched off, in file order, each once; any
    /// needs `mapDigest` -- UTA-0256 SS 4.6.
    std::vector<std::string> switchedOff;
    std::optional<Sky> sky; ///< at most one; needs `mapDigest` -- UTA-0350 SS 4.1
    std::vector<HiddenBrush> hidden; ///< in file order; any needs `mapDigest` -- UTA-0109 SS 4.6
    std::optional<Grade> grade; ///< at most one; needs no digest -- UTA-0053
    std::optional<Mist> mist;   ///< at most one; needs no digest -- UTA-0313
    std::vector<Build> builds; ///< in file order; any needs `mapDigest` -- UTA-0331

    friend bool operator==(const Recipe&, const Recipe&) = default;
};

/// SS 4.2's text. MalformedData naming the line for every refusal SS 4.2
/// lists; UnsupportedVersion, naming the line and both versions, for a
/// header above RECIPE_VERSION. `materials` comes back sorted; `lamps` keep
/// file order. A `[lamp]` needs header version 2, a `[sun]` version 3,
/// a `[switch-off]` or a lamp with no `fitting` version 4, a `[sky]`
/// version 5, a lamp's `mesh` version 6, a sky's `haze` version 7, a
/// `[hide]` version 8, a `[grade]` version 9, a material's
/// `replacement` version 10, a `[mist]` version 11, a `[build]`
/// version 12, a build's `sail` or a `[hide]` with no `cover` version 13,
/// a material's `acid` version 14 and its `housing` version 15.
[[nodiscard]] Result<Recipe> parse(std::string_view text);

/// SS 4.2's canonical form. `friendlyName` must hold no line break. The
/// header is the lowest version that holds the recipe -- 15 with
/// housing, 14 with acid, 13 with a sail or a
/// hidden brush with no cover, 12 with a build, 11
/// with mist, 10 with a
/// material's replacement key (UTA-0181), 9 with a grade, 8
/// with a hidden brush, 7 with a sky's haze
/// other than SKY_HAZE_DEFAULT, 6 with a lamp's mesh,
/// 5 with a sky, 4 with
/// a switched-off light or a lamp with no fitting, 3 with a sun, 2 with a
/// lamp, else 1 -- so
/// an older game still reads a recipe that needs no more.
[[nodiscard]] std::string write(const Recipe& recipe);

/// SHA-256 of the recipe's canonical bytes (SS 4.4). The map, its digest and
/// the friendly name are left out -- the first two are already in the bake
/// name, and a name changes no pixel. The bytes, in this order; a section the
/// recipe lacks adds none:
/// "A line" below is the text and a line break; a word is four bytes,
/// little-endian.
///   1. The line `uta-recipe-bake-<N>`, N the header write gives it.
///      A recipe using nothing a later version added keeps its older digest.
///   2. Each material, sorted: its texture as a line, then each override
///      field as a presence byte and, when present, its value as one byte;
///      `replacement` from version 10, `acid` from 14 and `housing` from 15,
///      each then in every material.
///   3. Each lamp, in file order (UTA-0256 SS 4.1): the line `lamp`; its
///      name and light as lines; its fitting's count as a word, then each
///      fitting brush as a line; its place and yaw as words; and, only when
///      it has a mesh, the line `mesh` and the mesh as a line.
///   4. The sun (UTA-0338 SS 4.1): the line `sun`, then five words.
///   5. The switched-off names (UTA-0256 SS 4.6): the line `switch-off`,
///      then each name as a line, in file order.
///   6. The sky (UTA-0350 SS 4.1): the line `sky`, each texture as a line,
///      then top and horizon, three bytes each, and clouds as a byte; its
///      haze, only when it is not SKY_HAZE_DEFAULT (UTA-0391), as the line
///      `haze` and a byte.
///   7. Each hidden brush, in file order (UTA-0109 SS 4.6): the line `hide`,
///      its name, brush and cover brush as lines, then its cover polygon as
///      a word.
///   8. The grade (UTA-0053): the line `grade`, then contrast, saturation
///      and warmth, a byte each.
///   9. The mist (UTA-0313): the line `mist`, then its strength as a byte.
///  10. Each build, in file order (UTA-0331): the line `build` and its name as
///      a line; its places' count as a word, then each place's three
///      coordinates and yaw as words; its parts' count as a word, then each
///      part's texture as a line, its beams' count as a word, and each beam's
///      from, to, width, sides and end width as words; then, only when the
///      part has sails, the line `sails`, their count as a word, and each
///      sail's four corners, three bellies and scale as words (UTA-0721).
[[nodiscard]] std::array<std::byte, 32> bakeDigest(const Recipe& recipe);

} // namespace uta::urecipe
