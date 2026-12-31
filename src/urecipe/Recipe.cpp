// The recipe format -- docs/specs/UTA-0113-recipe-format.md SS 4.2 and SS 4.4,
// its lamps, docs/specs/UTA-0256-added-lamps.md SS 4.1, its sun,
// docs/specs/UTA-0338-baked-sun.md SS 4.1, and the map's lights it switches
// off, UTA-0256 SS 4.6 (UTA-0308), and its painted sky opened,
// docs/specs/UTA-0350-painted-skies.md SS 4.1, with its haze (UTA-0391), its
// hidden brushes, docs/specs/UTA-0109-map-geometry.md SS 4.6 (UTA-0396), its
// colour grade (UTA-0053), and a material's replacement picture turned off,
// docs/specs/UTA-0181-replacement-folder.md SS 4.6, its mist (UTA-0313), and
// the shapes it builds (UTA-0331).

#include "urecipe/Recipe.h"

#include "core/Ascii.h"
#include "core/IniText.h"
#include "core/Sha256.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <format>
#include <numeric>
#include <optional>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

namespace uta::urecipe {
namespace {

/// UTA-0331: the keys a [build] gives once a copy, a change of texture and a
/// beam. A name here must be no other section's key, since the reader does not
/// know which section it is in.
constexpr std::array<std::string_view, 4> REPEATABLE{"place", "texture", "beam", "sail"};
constexpr ini::Format FORMAT{
    .noun = "recipe", .header = "ut-ants recipe ", .version = RECIPE_VERSION, .repeatable = REPEATABLE};
constexpr std::string_view HEADER = FORMAT.header;

/// The same fold umat::materialId lowers a texture's id with, so a recipe's
/// texture names compare equal to the ids the bake makes.
using uta::asciiFolded;
using ini::isBlank;
using ini::nameAfter;
using ini::quotedIfNeeded;
using ini::wordsOf;

std::unexpected<Error> refuse(std::size_t line, std::string_view why) { return ini::refuse(FORMAT, line, why); }

Result<bool> boolOf(std::string_view value, std::size_t line) { return ini::boolOf(FORMAT, value, line); }

Result<std::uint32_t> numberOf(std::string_view value, std::uint32_t max, std::size_t line) {
    return ini::numberOf(FORMAT, value, max, line);
}

Result<std::array<std::byte, 32>> sha256FromHex(std::string_view value, std::size_t line) {
    const auto nibble = [](char character) -> int {
        if (character >= '0' && character <= '9') return character - '0';
        if (character >= 'a' && character <= 'f') return character - 'a' + 10;
        if (character >= 'A' && character <= 'F') return character - 'A' + 10;
        return -1;
    };
    std::array<std::byte, 32> digest{};
    if (value.size() != digest.size() * 2) return refuse(line, "sha256 is not 64 hex digits");
    for (std::size_t i = 0; i < digest.size(); ++i) {
        const int high = nibble(value[2 * i]);
        const int low = nibble(value[2 * i + 1]);
        if (high < 0 || low < 0) return refuse(line, "sha256 is not 64 hex digits");
        digest[i] = static_cast<std::byte>(high * 16 + low);
    }
    return digest;
}

Result<std::string> textureOf(std::string_view name, std::size_t line) {
    if (name.empty()) return refuse(line, "[material] names no texture");
    if (std::ranges::any_of(name, isBlank)) return refuse(line, "a texture name holds no spaces");
    // write never quotes a list word, so one opening with `"` would not read back.
    if (name.find('"') != std::string_view::npos) return refuse(line, "a texture name holds no quotes");
    if (name.find('#') != std::string_view::npos)
        return refuse(line, "name the texture without #masked: both of its variants take the assignment");
    if (name.find('.') == std::string_view::npos)
        return refuse(line, "name the texture as <package>.<texture>");
    return asciiFolded(name);
}

/// The name in a `[lamp NAME]` or `[hide NAME]` heading: 1 to 32 of a-z, 0-9
/// and -, the one rule both sections share (UTA-0109 SS 4.6). `section` is the
/// heading's keyword, so a refusal names the section the player wrote.
Result<std::string> sectionNameOf(std::string_view section, std::string_view name, std::size_t line) {
    const bool good = !name.empty() && name.size() <= 32 && std::ranges::all_of(name, [](char character) {
        return (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') || character == '-';
    });
    if (!good)
        return refuse(line, std::format("'{}' is not a [{}] name: 1 to 32 of a-z, 0-9 and -", name, section));
    return std::string(name);
}

/// An actor's name as the map spells it: letters, digits and _.
bool isObjectName(std::string_view name) {
    return !name.empty() && std::ranges::all_of(name, [](char character) {
        return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z')
               || (character >= '0' && character <= '9') || character == '_';
    });
}

/// Three finite numbers. from_chars, not stod: no locale reaches it.
Result<std::array<float, 3>> pointOf(std::string_view value, std::size_t line) {
    const std::vector<std::string_view> words = wordsOf(value);
    std::array<float, 3> point{};
    bool good = words.size() == point.size();
    for (std::size_t i = 0; good && i < point.size(); ++i) {
        const auto [end, error] = std::from_chars(words[i].data(), words[i].data() + words[i].size(), point[i]);
        good = error == std::errc{} && end == words[i].data() + words[i].size() && std::isfinite(point[i]);
    }
    if (!good) return refuse(line, std::format("'{}' is not three finite numbers", value));
    return point;
}

Result<void> setLampKey(Recipe& recipe, std::string_view key, const std::string& value, std::uint32_t version,
                        std::size_t line) {
    AddedLamp& lamp = recipe.lamps.back();
    if (key == "light") {
        if (!isObjectName(value)) return refuse(line, std::format("'{}' is not an actor's name", value));
        lamp.light = value;
    } else if (key == "fitting") {
        if (wordsOf(value).empty()) return refuse(line, "fitting names no brush: leave the key out instead");
        // A set, not a scan of the list: a long line must not cost its square
        // (UTA-0533). `fitting` is given once a lamp, so the list starts empty.
        std::unordered_set<std::string> seen; // folded, as the baker matches names (UTA-0699)
        for (const std::string_view word : wordsOf(value)) {
            if (!isObjectName(word)) return refuse(line, std::format("'{}' is not an actor's name", word));
            if (!seen.insert(asciiFolded(word)).second)
                return refuse(line, std::format("the fitting names {} twice", word));
            if (lamp.fitting.size() == FITTING_LIMIT)
                return refuse(line, std::format("a fitting names at most {} brushes", FITTING_LIMIT));
            lamp.fitting.emplace_back(word);
        }
    } else if (key == "at") {
        UTA_TRY(lamp.at, pointOf(value, line));
        // UTA-0718: the edge of the world, as for a [build] point.
        if (std::ranges::any_of(lamp.at, [](float c) { return std::abs(c) > BUILD_REACH; }))
            return refuse(line, std::format("'{}' is past the edge of the world, {} units out", value, BUILD_REACH));
    } else if (key == "yaw") {
        UTA_TRY(lamp.yaw, numberOf(value, 65535, line));
    } else if (key == "mesh") {
        if (version < 6) return refuse(line, "a lamp's `mesh` needs `ut-ants recipe 6`");
        if (!isObjectName(value)) return refuse(line, std::format("'{}' is not an actor's name", value));
        lamp.mesh = value;
    } else {
        return refuse(line, std::format("[lamp] has no key '{}'", key));
    }
    return {};
}

Result<void> setSunKey(Recipe& recipe, std::string_view key, const std::string& value, std::uint32_t /*version*/,
                       std::size_t line) {
    Sun& sun = *recipe.sun;
    if (key == "yaw") {
        UTA_TRY(sun.yaw, numberOf(value, 65535, line));
    } else if (key == "pitch") {
        UTA_TRY(sun.pitch, numberOf(value, 16384, line));
        if (sun.pitch == 0) return refuse(line, "pitch is from 1 to 16384: a sun stands above the horizon");
    } else if (key == "hue" || key == "saturation") {
        UTA_TRY(const std::uint32_t number, numberOf(value, 255, line));
        (key == "hue" ? sun.hue : sun.saturation) = static_cast<std::uint8_t>(number);
    } else if (key == "brightness") {
        UTA_TRY(const std::uint32_t number, numberOf(value, 255, line));
        if (number == 0) return refuse(line, "brightness is from 1 to 255");
        sun.brightness = static_cast<std::uint8_t>(number);
    } else {
        return refuse(line, std::format("[sun] has no key '{}'", key));
    }
    return {};
}

/// UTA-0256 SS 4.6: `lights`, one or more actor names, none twice.
Result<void> setSwitchOffKey(Recipe& recipe, std::string_view key, const std::string& value,
                             std::uint32_t /*version*/, std::size_t line) {
    std::vector<std::string>& lights = recipe.switchedOff;
    if (key != "lights") return refuse(line, std::format("[switch-off] has no key '{}'", key));
    if (wordsOf(value).empty()) return refuse(line, "lights names no light");
    // A set, as for a lamp's fitting (UTA-0533); `lights` is given once.
    std::unordered_set<std::string> seen;
    for (const std::string_view word : wordsOf(value)) {
        if (!isObjectName(word)) return refuse(line, std::format("'{}' is not an actor's name", word));
        if (!seen.insert(asciiFolded(word)).second)
            return refuse(line, std::format("[switch-off] names {} twice", word));
        if (lights.size() == SWITCH_OFF_LIMIT)
            return refuse(line, std::format("[switch-off] names at most {} lights", SWITCH_OFF_LIMIT));
        lights.emplace_back(word);
    }
    return {};
}

/// UTA-0350 SS 4.1: six hex digits, an sRGB colour.
Result<std::array<std::uint8_t, 3>> colourOf(std::string_view value, std::size_t line) {
    std::array<std::uint8_t, 3> colour{};
    bool good = value.size() == 2 * colour.size();
    for (std::size_t i = 0; good && i < colour.size(); ++i) {
        const auto [end, error] = std::from_chars(value.data() + 2 * i, value.data() + 2 * i + 2, colour[i], 16);
        good = error == std::errc{} && end == value.data() + 2 * i + 2;
    }
    if (!good) return refuse(line, std::format("'{}' is not a colour: six hex digits, rrggbb", value));
    return colour;
}

/// UTA-0350 SS 4.1: `textures`, 1 to 8, none twice; `top`, `horizon`, `clouds`;
/// UTA-0391: `haze`, from version 7.
Result<void> setSkyKey(Recipe& recipe, std::string_view key, const std::string& value, std::uint32_t version,
                       std::size_t line) {
    Sky& sky = *recipe.sky;
    if (key == "textures") {
        if (wordsOf(value).empty()) return refuse(line, "textures names no texture");
        for (const std::string_view word : wordsOf(value)) {
            UTA_TRY(std::string texture, textureOf(word, line));
            if (std::ranges::find(sky.textures, texture) != sky.textures.end())
                return refuse(line, std::format("[sky] names {} twice", texture));
            if (sky.textures.size() == SKY_TEXTURE_LIMIT)
                return refuse(line, std::format("[sky] names at most {} textures", SKY_TEXTURE_LIMIT));
            sky.textures.push_back(std::move(texture));
        }
        std::ranges::sort(sky.textures);
    } else if (key == "top") {
        UTA_TRY(sky.top, colourOf(value, line));
    } else if (key == "horizon") {
        UTA_TRY(sky.horizon, colourOf(value, line));
    } else if (key == "clouds") {
        UTA_TRY(const std::uint32_t number, numberOf(value, 100, line));
        sky.clouds = static_cast<std::uint8_t>(number);
    } else if (key == "haze") {
        if (version < 7) return refuse(line, "a sky's `haze` needs `ut-ants recipe 7`");
        UTA_TRY(const std::uint32_t number, numberOf(value, SKY_HAZE_MAX, line));
        if (number < SKY_HAZE_MIN)
            return refuse(line, std::format("haze {} is below {}", number, SKY_HAZE_MIN));
        sky.haze = static_cast<std::uint8_t>(number);
    } else {
        return refuse(line, std::format("[sky] has no key '{}'", key));
    }
    return {};
}

/// UTA-0053: `contrast` 50 to 200 and `saturation` 0 to 200, in percent of
/// the picture's own; `warmth` -100 to 100, 0 for none. Each defaults to no
/// change.
Result<void> setGradeKey(Recipe& recipe, std::string_view key, const std::string& value,
                         std::uint32_t /*version*/, std::size_t line) {
    Grade& grade = *recipe.grade;
    if (key == "contrast") {
        UTA_TRY(const std::uint32_t number, numberOf(value, GRADE_CONTRAST_MAX, line));
        if (number < GRADE_CONTRAST_MIN)
            return refuse(line, std::format("contrast {} is below {}", number, GRADE_CONTRAST_MIN));
        grade.contrast = static_cast<std::uint8_t>(number);
    } else if (key == "saturation") {
        UTA_TRY(const std::uint32_t number, numberOf(value, GRADE_SATURATION_MAX, line));
        grade.saturation = static_cast<std::uint8_t>(number);
    } else if (key == "warmth") {
        // Signed, unlike every other number here. from_chars: no locale.
        int number = 0;
        const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), number);
        if (error != std::errc{} || end != value.data() + value.size() || number < -GRADE_WARMTH_LIMIT
            || number > GRADE_WARMTH_LIMIT)
            return refuse(line, std::format("'{}' is not a warmth from -{} to {}", value, GRADE_WARMTH_LIMIT,
                                            GRADE_WARMTH_LIMIT));
        grade.warmth = static_cast<std::int8_t>(number);
    } else {
        return refuse(line, std::format("[grade] has no key '{}'", key));
    }
    return {};
}

/// UTA-0313: `strength` 1 to 100, in percent; 100 when left out.
Result<void> setMistKey(Recipe& recipe, std::string_view key, const std::string& value, std::uint32_t /*version*/,
                        std::size_t line) {
    if (key != "strength") return refuse(line, std::format("[mist] has no key '{}'", key));
    UTA_TRY(const std::uint32_t number, numberOf(value, 100, line));
    if (number == 0) return refuse(line, "a mist's strength is not 0: leave [mist] out");
    recipe.mist->strength = static_cast<std::uint8_t>(number);
    return {};
}

/// UTA-0109 SS 4.6: `brush`, an actor's name; `cover`, an actor's name and
/// a polygon number.
Result<void> setHideKey(Recipe& recipe, std::string_view key, const std::string& value, std::uint32_t /*version*/,
                        std::size_t line) {
    HiddenBrush& hide = recipe.hidden.back();
    if (key == "brush") {
        if (!isObjectName(value)) return refuse(line, std::format("'{}' is not an actor's name", value));
        hide.brush = value;
    } else if (key == "cover") {
        const std::vector<std::string_view> words = wordsOf(value);
        if (words.size() != 2 || !isObjectName(words[0]))
            return refuse(line, std::format("'{}' is not a brush's name and a polygon number", value));
        UTA_TRY(hide.coverPolygon, numberOf(words[1], UINT32_MAX, line));
        hide.coverBrush = words[0];
    } else {
        return refuse(line, std::format("[hide] has no key '{}'", key));
    }
    return {};
}

/// Every number of `value`, or nullopt when a word of it is no finite number.
std::optional<std::vector<float>> numbersOf(std::string_view value) {
    std::vector<float> numbers;
    for (const std::string_view word : wordsOf(value)) {
        float number = 0;
        const auto [end, error] = std::from_chars(word.data(), word.data() + word.size(), number);
        if (error != std::errc{} || end != word.data() + word.size() || !std::isfinite(number)) return std::nullopt;
        numbers.push_back(number);
    }
    return numbers;
}

bool inReach(std::span<const float> coordinates) {
    return std::ranges::all_of(coordinates, [](float c) { return std::abs(c) <= BUILD_REACH; });
}

/// UTA-0721: a sail's four corners, its three bellies, and optionally its scale.
Result<Sail> sailOf(const std::string& value, std::size_t line) {
    const auto numbers = numbersOf(value);
    if (!numbers || numbers->size() < 15 || numbers->size() > 16 || !inReach(std::span(*numbers).first(12)))
        return refuse(line, std::format("'{}' is not a sail: x y z for each end of its head, then of its foot, how "
                                        "far its head, middle and foot belly out, and optionally its scale",
                                        value));
    const std::vector<float>& n = *numbers;
    Sail sail;
    for (std::size_t k = 0; k < 12; ++k) sail.corners[k / 3][k % 3] = n[k];
    for (std::size_t k = 0; k < 3; ++k) sail.belly[k] = n[12 + k];
    if (n.size() == 16) sail.scale = n[15];
    if (!(sail.scale > 0) || sail.scale > SAIL_SCALE_MAX)
        return refuse(line, std::format("a sail's scale is above 0 and at most {}", SAIL_SCALE_MAX));
    if (std::ranges::any_of(sail.belly, [](float belly) { return std::abs(belly) > SAIL_SPAN_MAX; }))
        return refuse(line, std::format("a sail bellies out at most {}", SAIL_SPAN_MAX));

    using Vec = std::array<double, 3>;
    const auto from = [&sail](std::size_t a, std::size_t b) {
        Vec span{};
        for (std::size_t k = 0; k < 3; ++k) span[k] = double{sail.corners[b][k]} - double{sail.corners[a][k]};
        return span;
    };
    const auto dot = [](const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    const Vec head = from(0, 1), foot = from(2, 3), left = from(0, 2), right = from(1, 3);
    for (const Vec& edge : {head, foot, left, right})
        if (dot(edge, edge) < 1 || dot(edge, edge) > double{SAIL_SPAN_MAX} * double{SAIL_SPAN_MAX})
            return refuse(line, std::format("each edge of a sail is 1 to {} units long", SAIL_SPAN_MAX));
    if (dot(head, foot) <= 0) return refuse(line, "a sail's foot runs the same way as its head");
    // The way it bellies is across the head and the drop, so they may not line up.
    const Vec drop{left[0] + right[0], left[1] + right[1], left[2] + right[2]};
    const double across = dot(head, drop);
    if (dot(head, head) * dot(drop, drop) - across * across < 1e-4 * dot(head, head) * dot(drop, drop))
        return refuse(line, "a sail's foot lies in line with its head");
    return sail;
}

/// UTA-0331: `place`, where a copy stands and an optional yaw; `texture`, what
/// the beams after it wear; `beam`, its two ends, its width, and optionally its
/// sides and its width at the far end; `sail` as sailOf reads it.
Result<void> setBuildKey(Recipe& recipe, std::string_view key, const std::string& value, std::uint32_t version,
                         std::size_t line) {
    Build& build = recipe.builds.back();
    const std::vector<std::string_view> words = wordsOf(value);
    if (key == "texture") {
        UTA_TRY(std::string texture, textureOf(value, line));
        if (build.parts.size() == BUILD_KEY_LIMIT)
            return refuse(line, std::format("a [build] changes texture at most {} times", BUILD_KEY_LIMIT));
        build.parts.push_back({.texture = std::move(texture), .beams = {}});
    } else if (key == "place") {
        const auto numbers = numbersOf(value);
        if (!numbers || numbers->size() < 3 || numbers->size() > 4 || !inReach(std::span(*numbers).first(3)))
            return refuse(line, std::format("'{}' is not a place: x y z, each within {} of 0, and an optional yaw",
                                            value, BUILD_REACH));
        BuildPlace place{.at = {(*numbers)[0], (*numbers)[1], (*numbers)[2]}, .yaw = 0};
        if (words.size() == 4) {
            UTA_TRY(place.yaw, numberOf(words[3], 65535, line));
        }
        if (build.places.size() == BUILD_KEY_LIMIT)
            return refuse(line, std::format("a [build] stands in at most {} places", BUILD_KEY_LIMIT));
        build.places.push_back(place);
    } else if (key == "beam") {
        const auto numbers = numbersOf(value);
        if (!numbers || numbers->size() < 7 || numbers->size() > 9 || !inReach(std::span(*numbers).first(6)))
            return refuse(line, std::format("'{}' is not a beam: x y z, x y z, a width, and optionally its sides and "
                                            "its width at the far end",
                                            value));
        const std::vector<float>& n = *numbers;
        Beam beam{.from = {n[0], n[1], n[2]}, .to = {n[3], n[4], n[5]}, .width = n[6]};
        if (words.size() >= 8) {
            UTA_TRY(beam.sides, numberOf(words[7], BEAM_SIDES_MAX, line));
            if (beam.sides < BEAM_SIDES_MIN)
                return refuse(line, std::format("a beam has {} to {} sides", BEAM_SIDES_MIN, BEAM_SIDES_MAX));
        }
        beam.endWidth = n.size() == 9 ? n[8] : beam.width;
        for (const float width : {beam.width, beam.endWidth})
            if (width <= 0 || width > BEAM_WIDTH_MAX)
                return refuse(line, std::format("a beam's width is above 0 and at most {}", BEAM_WIDTH_MAX));
        const auto apart = [&beam](std::size_t axis) { return double{beam.to[axis]} - double{beam.from[axis]}; };
        if (apart(0) * apart(0) + apart(1) * apart(1) + apart(2) * apart(2) < 1)
            return refuse(line, "a beam's ends are at least a unit apart");
        if (build.parts.empty()) return refuse(line, "a `texture` must come before the first `beam`");
        std::size_t beams = 0;
        for (const BuildPart& part : build.parts) beams += part.beams.size();
        if (beams == BUILD_KEY_LIMIT)
            return refuse(line, std::format("a [build] holds at most {} beams", BUILD_KEY_LIMIT));
        build.parts.back().beams.push_back(beam);
    } else if (key == "sail") {
        if (version < 13) return refuse(line, "`sail` needs `ut-ants recipe 13`");
        UTA_TRY(const Sail sail, sailOf(value, line));
        if (build.parts.empty()) return refuse(line, "a `texture` must come before the first `sail`");
        build.parts.back().sails.push_back(sail);
    } else {
        return refuse(line, std::format("[build] has no key '{}'", key));
    }
    return {};
}

/// The beams `recipe` draws, each copy counted.
std::size_t builtBeams(const Recipe& recipe) {
    std::size_t total = 0;
    for (const Build& build : recipe.builds)
        for (const BuildPart& part : build.parts) total += part.beams.size() * build.places.size();
    return total;
}

/// The sails `recipe` draws, each copy counted.
std::size_t builtSails(const Recipe& recipe) {
    std::size_t total = 0;
    for (const Build& build : recipe.builds)
        for (const BuildPart& part : build.parts) total += part.sails.size() * build.places.size();
    return total;
}

/// The lowest version that holds `recipe`: 15 with housing (UTA-0157),
/// 14 with acid (UTA-0686), 13 with a sail or a hidden brush
/// with no cover (UTA-0721), 12 with a build (UTA-0331), 11 with mist (UTA-0313), 10 with a
/// material's replacement key (UTA-0181), 9 with a grade (UTA-0053), 8 with
/// a hidden brush (UTA-0109
/// SS 4.6), 7 with a sky's haze other than the
/// default (UTA-0391), 6 with a lamp's mesh (UTA-0256 SS 4.1), 5 with a sky
/// (UTA-0350 SS 4.1),
/// 4 with a switched-off light or a lamp with no fitting (UTA-0256 SS 4.6),
/// 3 with a sun, 2 with a lamp, else 1.
std::uint32_t versionOf(const Recipe& recipe) {
    const auto hasSail = [](const Build& build) {
        return std::ranges::any_of(build.parts, [](const BuildPart& part) { return !part.sails.empty(); });
    };
    if (std::ranges::any_of(recipe.materials,
                            [](const MaterialAssignment& material) { return material.housing.has_value(); }))
        return 15;
    if (std::ranges::any_of(recipe.materials,
                            [](const MaterialAssignment& material) { return material.acid.has_value(); }))
        return 14;
    if (std::ranges::any_of(recipe.builds, hasSail)
        || std::ranges::any_of(recipe.hidden, [](const HiddenBrush& hide) { return hide.coverBrush.empty(); }))
        return 13;
    if (!recipe.builds.empty()) return 12;
    if (recipe.mist) return 11;
    if (std::ranges::any_of(recipe.materials,
                            [](const MaterialAssignment& material) { return material.replacement.has_value(); }))
        return 10;
    if (recipe.grade) return 9;
    if (!recipe.hidden.empty()) return 8;
    if (recipe.sky && recipe.sky->haze != SKY_HAZE_DEFAULT) return 7;
    if (std::ranges::any_of(recipe.lamps, [](const AddedLamp& lamp) { return !lamp.mesh.empty(); })) return 6;
    if (recipe.sky) return 5;
    if (!recipe.switchedOff.empty()
        || std::ranges::any_of(recipe.lamps, [](const AddedLamp& lamp) { return lamp.fitting.empty(); }))
        return 4;
    if (recipe.sun) return 3;
    return recipe.lamps.empty() ? 1 : 2;
}

Result<void> setMapKey(Recipe& recipe, std::string_view key, const std::string& value, std::uint32_t /*version*/,
                       std::size_t line) {
    if (key == "file") {
        if (value.empty()) return refuse(line, "file names no map");
        recipe.map = asciiFolded(value);
    } else if (key == "sha256") {
        UTA_TRY(recipe.mapDigest, sha256FromHex(value, line));
    } else if (key == "name") {
        recipe.friendlyName = value;
    } else {
        return refuse(line, std::format("[map] has no key '{}'", key));
    }
    return {};
}

Result<void> setMaterialKey(Recipe& recipe, std::string_view key, const std::string& value,
                            std::uint32_t version, std::size_t line) {
    MaterialAssignment& material = recipe.materials.back();
    if (key == "metallic") {
        UTA_TRY(material.metallic, boolOf(value, line));
    } else if (key == "emissive") {
        UTA_TRY(material.emissive, boolOf(value, line));
    } else if (key == "base-roughness" || key == "emissive-threshold" || key == "parallax-depth") {
        UTA_TRY(const std::uint32_t number, numberOf(value, 255, line));
        auto& field = key == "base-roughness"       ? material.baseRoughness
                      : key == "emissive-threshold" ? material.emissiveThreshold
                                                    : material.parallaxDepth;
        field = static_cast<std::uint8_t>(number);
    } else if (key == "upscale") {
        UTA_TRY(const std::uint32_t number, numberOf(value, 4, line));
        if (number != 1 && number != 2 && number != 4) return refuse(line, "upscale is 1, 2 or 4");
        material.upscale = number;
    } else if (key == "replacement") {
        if (version < 10) return refuse(line, "`replacement` needs `ut-ants recipe 10`");
        UTA_TRY(material.replacement, boolOf(value, line));
    } else if (key == "acid") {
        if (version < 14) return refuse(line, "`acid` needs `ut-ants recipe 14`");
        UTA_TRY(material.acid, boolOf(value, line));
    } else if (key == "housing") {
        if (version < 15) return refuse(line, "`housing` needs `ut-ants recipe 15`");
        UTA_TRY(material.housing, boolOf(value, line));
    } else {
        return refuse(line, std::format("[material] has no key '{}'", key));
    }
    return {};
}

std::vector<MaterialAssignment> sortedMaterials(const Recipe& recipe) {
    std::vector<MaterialAssignment> sorted = recipe.materials;
    std::ranges::sort(sorted, {}, &MaterialAssignment::texture);
    return sorted;
}

// Opening a section: each kind's opener checks the heading's name, makes the
// section in `recipe`, and returns the name it is stored under ("" for a
// kind with no name). `lines` holds where each earlier section of that kind
// opened.
using Opener = Result<std::string> (*)(Recipe& recipe, std::string_view name, std::span<const std::size_t> lines,
                                       std::size_t line);
using Setter = Result<void> (*)(Recipe& recipe, std::string_view key, const std::string& value,
                                std::uint32_t version, std::size_t line);

Result<std::string> openNothing(Recipe&, std::string_view, std::span<const std::size_t>, std::size_t) {
    return std::string();
}

Result<std::string> openSun(Recipe& recipe, std::string_view, std::span<const std::size_t>, std::size_t) {
    recipe.sun.emplace();
    return std::string();
}

Result<std::string> openSky(Recipe& recipe, std::string_view, std::span<const std::size_t>, std::size_t) {
    recipe.sky.emplace();
    return std::string();
}

Result<std::string> openGrade(Recipe& recipe, std::string_view, std::span<const std::size_t>, std::size_t) {
    recipe.grade.emplace();
    return std::string();
}

Result<std::string> openMist(Recipe& recipe, std::string_view, std::span<const std::size_t>, std::size_t) {
    recipe.mist.emplace();
    return std::string();
}

Result<std::string> openMaterial(Recipe& recipe, std::string_view name, std::span<const std::size_t>,
                                 std::size_t line) {
    // A repeat is refused by parse once every section is read: a scan here
    // would cost the square of the material count (UTA-0533).
    UTA_TRY(std::string texture, textureOf(name, line));
    recipe.materials.push_back(MaterialAssignment{.texture = texture});
    return texture;
}

/// A `[keyword NAME]` section that repeats, at most `limit` times and each
/// name once. `tooMany` names them in the refusal past the limit.
template <typename Section>
Result<std::string> openNamed(std::vector<Section>& sections, std::string_view keyword, std::size_t limit,
                              std::string_view tooMany, std::string_view name, std::span<const std::size_t> lines,
                              std::size_t line) {
    UTA_TRY(std::string valid, sectionNameOf(keyword, name, line));
    for (std::size_t i = 0; i < sections.size(); ++i)
        if (sections[i].name == valid)
            return refuse(line, std::format("[{} {}] is given twice; the first is on line {}", keyword, valid,
                                            lines[i]));
    if (sections.size() == limit) return refuse(line, std::format("a recipe holds at most {} {}", limit, tooMany));
    sections.push_back(Section{.name = valid});
    return valid;
}

Result<std::string> openLamp(Recipe& recipe, std::string_view name, std::span<const std::size_t> lines,
                             std::size_t line) {
    return openNamed(recipe.lamps, "lamp", LAMP_LIMIT, "lamps", name, lines, line);
}

Result<std::string> openHide(Recipe& recipe, std::string_view name, std::span<const std::size_t> lines,
                             std::size_t line) {
    return openNamed(recipe.hidden, "hide", HIDE_LIMIT, "[hide] sections", name, lines, line);
}

Result<std::string> openBuild(Recipe& recipe, std::string_view name, std::span<const std::size_t> lines,
                              std::size_t line) {
    return openNamed(recipe.builds, "build", BUILD_LIMIT, "[build] sections", name, lines, line);
}

/// A key a section must give, checked when the section closes. It is
/// required only in recipes below version `below`.
struct RequiredKey {
    std::string_view key;
    std::uint32_t below = UINT32_MAX;
};

/// One kind of section, and everything parse checks about it.
struct Kind {
    std::string_view keyword;
    std::uint32_t version; ///< the lowest recipe version it may appear in
    bool named;            ///< `[keyword NAME]`, any number; else a bare `[keyword]`, at most one
    std::span<const RequiredKey> required;
    /// Not empty: the section needs the map's digest, and this is what
    /// "means nothing in another file" without it.
    std::string_view meaningless;
    Opener open;
    Setter set;
};

// UTA-0256 SS 4.6: a lamp's `fitting` is required only below version 4.
constexpr RequiredKey LAMP_KEYS[] = {{"light"}, {"fitting", 4}, {"at"}};
constexpr RequiredKey SUN_KEYS[] = {{"yaw"}, {"pitch"}, {"hue"}, {"saturation"}, {"brightness"}};
constexpr RequiredKey SWITCH_OFF_KEYS[] = {{"lights"}};
constexpr RequiredKey SKY_KEYS[] = {{"textures"}};
// UTA-0721: from version 13 a hidden brush may leave no opening to cover, and
// a build may be sails alone; parse refuses one that draws nothing.
constexpr RequiredKey HIDE_KEYS[] = {{"brush"}, {"cover", 13}};
constexpr RequiredKey BUILD_KEYS[] = {{"place"}, {"texture"}, {"beam", 13}};

// A new kind of section is a row here, its member in Recipe.h, and its
// lines in versionOf, write and bakeDigest, and in Recipe.h's version lists
// at its header, parse and write. Rows needing the map's digest are refused
// in this order when it is missing. [map]'s `file` is not a required key:
// it is checked once the whole recipe is read.
constexpr std::array<Kind, 10> KINDS{{
    {"map", 1, false, {}, {}, openNothing, setMapKey},
    {"material", 1, true, {}, {}, openMaterial, setMaterialKey},
    {"lamp", 2, true, LAMP_KEYS, "actor names and places mean", openLamp, setLampKey},
    {"sun", 3, false, SUN_KEYS, "where the sky is open means", openSun, setSunKey},
    {"switch-off", 4, false, SWITCH_OFF_KEYS, "actor names mean", openNothing, setSwitchOffKey},
    {"sky", 5, false, SKY_KEYS, "which textures paint the sky means", openSky, setSkyKey},
    {"hide", 8, true, HIDE_KEYS, "actor names mean", openHide, setHideKey},
    // UTA-0053: a look means the same in any file, so it needs no digest.
    {"grade", 9, false, {}, {}, openGrade, setGradeKey},
    {"mist", 11, false, {}, {}, openMist, setMistKey},
    {"build", 12, true, BUILD_KEYS, "places mean", openBuild, setBuildKey},
}};
constexpr std::size_t MAP = 0;
static_assert(KINDS[MAP].keyword == "map");
constexpr std::size_t MATERIAL = 1;
static_assert(KINDS[MATERIAL].keyword == "material");
constexpr std::size_t BUILD = 9;
static_assert(KINDS[BUILD].keyword == "build");

/// The first [material NAME] in the file that repeats an earlier one: sorted
/// once rather than scanned per section. `lines` is where each opened, in the
/// order the materials were read.
std::optional<std::pair<std::size_t, std::string_view>> firstRepeat(const std::vector<MaterialAssignment>& materials,
                                                                     std::span<const std::size_t> lines) {
    std::vector<std::size_t> order(materials.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::ranges::stable_sort(order, {}, [&](std::size_t i) -> const std::string& { return materials[i].texture; });
    std::optional<std::size_t> first;
    for (std::size_t k = 1; k < order.size(); ++k)
        if (materials[order[k]].texture == materials[order[k - 1]].texture && (!first || order[k] < *first))
            first = order[k];
    if (!first) return std::nullopt;
    return std::pair{lines[*first], std::string_view(materials[*first].texture)};
}

/// The kind a heading opens, and the name it gives; nullopt for no kind.
std::optional<std::pair<std::size_t, std::string_view>> kindOf(std::string_view heading) {
    for (std::size_t kind = 0; kind < KINDS.size(); ++kind) {
        if (!KINDS[kind].named) {
            if (heading == KINDS[kind].keyword) return std::pair{kind, std::string_view()};
        } else if (const std::optional<std::string_view> name = nameAfter(heading, KINDS[kind].keyword)) {
            return std::pair{kind, *name};
        }
    }
    return std::nullopt;
}

} // namespace

Result<Recipe> parse(std::string_view text) {
    ini::Reader reader(FORMAT, text);
    Recipe recipe;
    std::size_t headerLine = 1;
    // Where each section opened, one list per row of KINDS.
    std::array<std::vector<std::size_t>, KINDS.size()> opened;
    std::optional<std::size_t> in; // the open section's row of KINDS
    std::string inName;            // its name, for a named kind
    const auto sectionComplete = [&]() -> Result<void> {
        if (!in) return {};
        const Kind& kind = KINDS[*in];
        for (const RequiredKey& required : kind.required)
            if (reader.version() < required.below && !reader.keysSeen().contains(required.key)) {
                const std::string label = kind.named ? std::format("[{} {}]", kind.keyword, inName)
                                                     : std::format("[{}]", kind.keyword);
                return refuse(opened[*in].back(), std::format("{} has no `{}`", label, required.key));
            }
        if (*in == BUILD && !reader.keysSeen().contains("beam") && !reader.keysSeen().contains("sail"))
            return refuse(opened[*in].back(), std::format("[build {}] has no `beam` and no `sail`", inName));
        return {};
    };

    while (true) {
        UTA_TRY(const std::optional<ini::Line> next, reader.next());
        if (!next) break;
        const std::size_t line = next->number;
        if (next->kind == ini::Line::Kind::Header) {
            headerLine = line;
        } else if (next->kind == ini::Line::Kind::Heading) {
            UTA_CHECK(sectionComplete());
            const auto found = kindOf(next->heading);
            if (!found) return refuse(line, std::format("there is no [{}] section", next->heading));
            const auto [kind, name] = *found;
            std::vector<std::size_t>& lines = opened[kind];
            if (reader.version() < KINDS[kind].version)
                return refuse(line, std::format("a [{}] needs `ut-ants recipe {}`", KINDS[kind].keyword,
                                                KINDS[kind].version));
            if (!KINDS[kind].named && !lines.empty())
                return refuse(line, std::format("a second [{}]; the first is on line {}", KINDS[kind].keyword,
                                                lines.front()));
            UTA_TRY(inName, KINDS[kind].open(recipe, name, lines, line));
            lines.push_back(line);
            in = kind;
        } else {
            UTA_CHECK(KINDS[*in].set(recipe, next->key, next->value, reader.version(), line));
        }
    }

    if (opened[MAP].empty()) return refuse(headerLine, "the recipe has no [map] section");
    // setMapKey refuses an empty `file`, so an empty map name means none.
    if (recipe.map.empty()) return refuse(opened[MAP].front(), "[map] has no `file`");
    UTA_CHECK(sectionComplete());
    if (const auto repeat = firstRepeat(recipe.materials, opened[MATERIAL]))
        return refuse(repeat->first, std::format("[material {}] is given twice", repeat->second));
    // Every section naming the map's actors, places or textures needs the
    // map's digest: those mean nothing in another file. The first such
    // kind, in KINDS order, is the one refused, at its first section.
    for (std::size_t kind = 0; kind < KINDS.size(); ++kind)
        if (!KINDS[kind].meaningless.empty() && !opened[kind].empty() && !recipe.mapDigest)
            return refuse(opened[kind].front(),
                          std::format("a recipe with a [{}] must give the map's sha256 in [map]: {} "
                                      "nothing in another file",
                                      KINDS[kind].keyword, KINDS[kind].meaningless));
    if (builtBeams(recipe) > BUILT_BEAM_LIMIT)
        return refuse(opened[BUILD].front(), std::format("the recipe's [build]s draw over {} beams, every copy counted",
                                                         BUILT_BEAM_LIMIT));
    if (builtSails(recipe) > BUILT_SAIL_LIMIT)
        return refuse(opened[BUILD].front(), std::format("the recipe's [build]s draw over {} sails, every copy counted",
                                                         BUILT_SAIL_LIMIT));
    std::ranges::sort(recipe.materials, {}, &MaterialAssignment::texture);
    return recipe;
}

std::string write(const Recipe& recipe) {
    const std::uint32_t version = versionOf(recipe);
    std::string out = std::format("{}{}\n\n[map]\nfile = {}\n", HEADER, version,
                                  quotedIfNeeded(recipe.map, false));
    if (recipe.mapDigest) {
        out += "sha256 = ";
        for (const std::byte part : *recipe.mapDigest) out += std::format("{:02x}", std::to_integer<unsigned>(part));
        out += '\n';
    }
    if (!recipe.friendlyName.empty()) out += "name = " + quotedIfNeeded(recipe.friendlyName, true) + "\n";

    const auto boolean = [](bool value) { return value ? "true" : "false"; };
    for (const MaterialAssignment& material : sortedMaterials(recipe)) {
        out += std::format("\n[material {}]\n", material.texture);
        if (material.metallic) out += std::format("metallic = {}\n", boolean(*material.metallic));
        if (material.emissive) out += std::format("emissive = {}\n", boolean(*material.emissive));
        if (material.baseRoughness) out += std::format("base-roughness = {}\n", *material.baseRoughness);
        if (material.emissiveThreshold)
            out += std::format("emissive-threshold = {}\n", *material.emissiveThreshold);
        if (material.parallaxDepth) out += std::format("parallax-depth = {}\n", *material.parallaxDepth);
        if (material.upscale) out += std::format("upscale = {}\n", *material.upscale);
        if (material.replacement) out += std::format("replacement = {}\n", boolean(*material.replacement));
        if (material.acid) out += std::format("acid = {}\n", boolean(*material.acid));
        if (material.housing) out += std::format("housing = {}\n", boolean(*material.housing));
    }
    for (const AddedLamp& lamp : recipe.lamps) {
        out += std::format("\n[lamp {}]\nlight = {}\n", lamp.name, lamp.light);
        if (!lamp.fitting.empty()) {
            out += "fitting =";
            for (const std::string& brush : lamp.fitting) out += ' ' + brush;
            out += '\n';
        }
        out += std::format("at = {} {} {}\n", lamp.at[0], lamp.at[1], lamp.at[2]);
        if (lamp.yaw != 0) out += std::format("yaw = {}\n", lamp.yaw);
        if (!lamp.mesh.empty()) out += std::format("mesh = {}\n", lamp.mesh);
    }
    if (recipe.sun)
        out += std::format("\n[sun]\nyaw = {}\npitch = {}\nhue = {}\nsaturation = {}\nbrightness = {}\n",
                           recipe.sun->yaw, recipe.sun->pitch, recipe.sun->hue, recipe.sun->saturation,
                           recipe.sun->brightness);
    if (!recipe.switchedOff.empty()) {
        out += "\n[switch-off]\nlights =";
        for (const std::string& light : recipe.switchedOff) out += ' ' + light;
        out += '\n';
    }
    if (recipe.sky) {
        out += "\n[sky]\ntextures =";
        for (const std::string& texture : recipe.sky->textures) out += ' ' + texture;
        const auto hex = [](const std::array<std::uint8_t, 3>& colour) {
            return std::format("{:02x}{:02x}{:02x}", colour[0], colour[1], colour[2]);
        };
        out += std::format("\ntop = {}\nhorizon = {}\nclouds = {}\n", hex(recipe.sky->top),
                           hex(recipe.sky->horizon), recipe.sky->clouds);
        if (recipe.sky->haze != SKY_HAZE_DEFAULT) out += std::format("haze = {}\n", recipe.sky->haze);
    }
    for (const HiddenBrush& hide : recipe.hidden) {
        out += std::format("\n[hide {}]\nbrush = {}\n", hide.name, hide.brush);
        if (!hide.coverBrush.empty()) out += std::format("cover = {} {}\n", hide.coverBrush, hide.coverPolygon);
    }
    if (recipe.grade)
        out += std::format("\n[grade]\ncontrast = {}\nsaturation = {}\nwarmth = {}\n", recipe.grade->contrast,
                           recipe.grade->saturation, recipe.grade->warmth);
    if (recipe.mist) out += std::format("\n[mist]\nstrength = {}\n", recipe.mist->strength);
    const auto point = [](const std::array<float, 3>& at) { return std::format("{} {} {}", at[0], at[1], at[2]); };
    for (const Build& build : recipe.builds) {
        out += std::format("\n[build {}]\n", build.name);
        for (const BuildPlace& place : build.places) {
            out += std::format("place = {}", point(place.at));
            if (place.yaw != 0) out += std::format(" {}", place.yaw);
            out += '\n';
        }
        for (const BuildPart& part : build.parts) {
            out += std::format("texture = {}\n", part.texture);
            for (const Beam& beam : part.beams) {
                out += std::format("beam = {} {} {}", point(beam.from), point(beam.to), beam.width);
                if (beam.sides != BEAM_SIDES_DEFAULT || beam.endWidth != beam.width)
                    out += std::format(" {}", beam.sides);
                if (beam.endWidth != beam.width) out += std::format(" {}", beam.endWidth);
                out += '\n';
            }
            for (const Sail& sail : part.sails) {
                out += "sail =";
                for (const std::array<float, 3>& corner : sail.corners) out += ' ' + point(corner);
                out += ' ' + point(sail.belly);
                if (sail.scale != 1) out += std::format(" {}", sail.scale);
                out += '\n';
            }
        }
    }
    return out;
}

/// The byte order is listed once, at bakeDigest in Recipe.h.
std::array<std::byte, 32> bakeDigest(const Recipe& recipe) {
    Sha256 hasher;
    const auto addText = [&hasher](std::string_view text) {
        hasher.add(std::as_bytes(std::span<const char>(text.data(), text.size())));
    };
    const auto addByte = [&hasher](std::uint32_t value) {
        const std::byte byte = static_cast<std::byte>(value);
        hasher.add(std::span<const std::byte>(&byte, 1));
    };
    // Each field as a presence byte, then its value as one byte when present.
    const auto addField = [&addByte](const auto& field) {
        addByte(field.has_value() ? 1 : 0);
        if (field.has_value()) addByte(static_cast<std::uint32_t>(*field));
    };

    const std::uint32_t version = versionOf(recipe);
    addText(std::format("uta-recipe-bake-{}\n", version));
    for (const MaterialAssignment& material : sortedMaterials(recipe)) {
        addText(material.texture);
        addText("\n");
        addField(material.metallic);
        addField(material.emissive);
        addField(material.baseRoughness);
        addField(material.emissiveThreshold);
        addField(material.parallaxDepth);
        addField(material.upscale);
        // UTA-0181 SS 4.6: only from version 10, so an older recipe keeps its
        // digest, and there in every material, so each stays one length.
        if (version >= 10) addField(material.replacement);
        if (version >= 14) addField(material.acid); // UTA-0686, the same
        if (version >= 15) addField(material.housing); // UTA-0157
    }
    // UTA-0256 SS 4.1: each lamp in file order, every text ended by a line
    // break and every number as four little-endian bytes.
    const auto addWord = [&addByte](std::uint32_t value) {
        for (int shift = 0; shift < 32; shift += 8) addByte((value >> shift) & 0xFF);
    };
    for (const AddedLamp& lamp : recipe.lamps) {
        addText("lamp\n");
        addText(lamp.name);
        addText("\n");
        addText(lamp.light);
        addText("\n");
        addWord(static_cast<std::uint32_t>(lamp.fitting.size()));
        for (const std::string& brush : lamp.fitting) {
            addText(brush);
            addText("\n");
        }
        for (const float coordinate : lamp.at) addWord(std::bit_cast<std::uint32_t>(coordinate));
        addWord(lamp.yaw);
        // UTA-0256 SS 4.1, version 6: the mesh only when there is one, so a
        // recipe without keeps its digest.
        if (!lamp.mesh.empty()) {
            addText("mesh\n");
            addText(lamp.mesh);
            addText("\n");
        }
    }
    // UTA-0338 SS 4.1: the sun after the lamps, each field as four bytes.
    if (recipe.sun) {
        addText("sun\n");
        for (const std::uint32_t field : {recipe.sun->yaw, recipe.sun->pitch, std::uint32_t{recipe.sun->hue},
                                          std::uint32_t{recipe.sun->saturation}, std::uint32_t{recipe.sun->brightness}})
            addWord(field);
    }
    // UTA-0256 SS 4.6: the switched-off names, in file order.
    if (!recipe.switchedOff.empty()) {
        addText("switch-off\n");
        for (const std::string& light : recipe.switchedOff) {
            addText(light);
            addText("\n");
        }
    }
    // UTA-0350 SS 4.1: the sky -- its textures in order, each ended by a line
    // break, then its seven bytes.
    if (recipe.sky) {
        addText("sky\n");
        for (const std::string& texture : recipe.sky->textures) {
            addText(texture);
            addText("\n");
        }
        for (const std::uint8_t part : recipe.sky->top) addByte(part);
        for (const std::uint8_t part : recipe.sky->horizon) addByte(part);
        addByte(recipe.sky->clouds);
        // UTA-0391: the haze only where it is not the default, so a sky
        // without one keeps the digest it had before haze existed.
        if (recipe.sky->haze != SKY_HAZE_DEFAULT) {
            addText("haze\n");
            addByte(recipe.sky->haze);
        }
    }
    // UTA-0109 SS 4.6: the hidden brushes, in file order.
    for (const HiddenBrush& hide : recipe.hidden) {
        addText("hide\n");
        for (const std::string& text : {hide.name, hide.brush, hide.coverBrush}) {
            addText(text);
            addText("\n");
        }
        addWord(hide.coverPolygon);
    }
    // UTA-0053: the grade, its three numbers as one byte each.
    if (recipe.grade) {
        addText("grade\n");
        addByte(recipe.grade->contrast);
        addByte(recipe.grade->saturation);
        addByte(static_cast<std::uint8_t>(recipe.grade->warmth));
    }
    // UTA-0313: the mist, one byte.
    if (recipe.mist) {
        addText("mist\n");
        addByte(recipe.mist->strength);
    }
    // UTA-0331: the builds, in file order.
    const auto addNumber = [&addWord](float number) { addWord(std::bit_cast<std::uint32_t>(number)); };
    for (const Build& build : recipe.builds) {
        addText("build\n");
        addText(build.name);
        addText("\n");
        addWord(static_cast<std::uint32_t>(build.places.size()));
        for (const BuildPlace& place : build.places) {
            for (const float coordinate : place.at) addNumber(coordinate);
            addWord(place.yaw);
        }
        addWord(static_cast<std::uint32_t>(build.parts.size()));
        for (const BuildPart& part : build.parts) {
            addText(part.texture);
            addText("\n");
            addWord(static_cast<std::uint32_t>(part.beams.size()));
            for (const Beam& beam : part.beams) {
                for (const float coordinate : beam.from) addNumber(coordinate);
                for (const float coordinate : beam.to) addNumber(coordinate);
                addNumber(beam.width);
                addWord(beam.sides);
                addNumber(beam.endWidth);
            }
            // UTA-0721: only when there are some, so a build of beams keeps its digest.
            if (part.sails.empty()) continue;
            addText("sails\n");
            addWord(static_cast<std::uint32_t>(part.sails.size()));
            for (const Sail& sail : part.sails) {
                for (const std::array<float, 3>& corner : sail.corners)
                    for (const float coordinate : corner) addNumber(coordinate);
                for (const float belly : sail.belly) addNumber(belly);
                addNumber(sail.scale);
            }
        }
    }
    return hasher.finish();
}

} // namespace uta::urecipe
