// Text in a real typeface -- UTA-0184. Needs no window: Painter.h draws what
// this measures and rasterises.
//
// Text is UTF-8. A byte that is not part of a valid character, and a character
// the typeface lacks, take the typeface's own missing-glyph box. Sizes are the
// typeface's em, in pixels.

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace uta::client {

/// What a malformed byte reads as: Unicode's replacement character.
inline constexpr char32_t MALFORMED_CHARACTER = 0xFFFD;

/// The character at the front of `text`, which must not be empty, and the
/// bytes it takes. A malformed byte is one byte long.
struct Character {
    char32_t codepoint = 0;
    std::size_t bytes = 1;
};
[[nodiscard]] Character firstCharacter(std::string_view text);

/// One rasterised character: how much of each pixel it covers, row by row from
/// the top. `left` and `top` place it from the pen on the baseline, y down.
struct GlyphPicture {
    int left = 0, top = 0, width = 0, height = 0;
    std::vector<std::uint8_t> coverage;
};

class Font {
public:
    /// The launcher's two weights, built into the program.
    [[nodiscard]] static const Font& regular();
    [[nodiscard]] static const Font& bold();

    /// How far the pen moves over `text`, kerning included.
    [[nodiscard]] float width(std::string_view text, float size) const;

    /// The pen's move from `from` to `to`, or past `from` when `to` is 0.
    [[nodiscard]] float advance(char32_t from, char32_t to, float size) const;

    /// A capital letter's height.
    [[nodiscard]] float capHeight(float size) const;

    /// `text`, or as much of its start as fits `room` with an ellipsis after
    /// it. Empty when not even the ellipsis fits.
    [[nodiscard]] std::string clipped(std::string_view text, float room, float size) const;

    /// As much of the end of `text` as fits `room`: a field shows where the
    /// typing is.
    [[nodiscard]] std::string_view ending(std::string_view text, float room, float size) const;

    /// `text` broken into lines no wider than `room`: at each newline, and
    /// between words where a line would run over, or inside a word wider than
    /// `room`. A line always takes one character, and there is always a line.
    [[nodiscard]] std::vector<std::string> wrapped(std::string_view text, float room, float size) const;

    [[nodiscard]] GlyphPicture picture(char32_t codepoint, float size) const;

private:
    struct Face;
    /// `bytes` is one of the embedded files, which outlive every Font.
    explicit Font(std::span<const unsigned char> bytes);

    /// The bytes of the longest start of `text` that fits `room`.
    [[nodiscard]] std::size_t fitting(std::string_view text, float room, float size) const;

    std::shared_ptr<const Face> face_;
};

} // namespace uta::client
