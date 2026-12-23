// Font.h says what this is. The single translation unit that instantiates
// stb_truetype; third_party/stb/README.md records the copy.

#include "Font.h"

#include "AtkinsonHyperlegible-Bold.h"
#include "AtkinsonHyperlegible-Regular.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

// stb_truetype trusts its file. Only the embedded ones reach it.
#define STBTT_assert(x) ((void)0)
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

namespace uta::client {

namespace {

constexpr std::string_view ELLIPSIS = "\xE2\x80\xA6";

} // namespace

Character firstCharacter(std::string_view text) {
    constexpr Character MALFORMED{MALFORMED_CHARACTER, 1};
    const auto byte = [&](std::size_t i) { return static_cast<unsigned char>(text[i]); };
    const unsigned lead = byte(0);
    if (lead < 0x80) return {lead, 1};
    const std::size_t length = (lead & 0xE0) == 0xC0 ? 2 : (lead & 0xF0) == 0xE0 ? 3 : (lead & 0xF8) == 0xF0 ? 4 : 0;
    if (length == 0 || text.size() < length) return MALFORMED;
    char32_t codepoint = lead & (0x7Fu >> length);
    for (std::size_t i = 1; i < length; ++i) {
        if ((byte(i) & 0xC0) != 0x80) return MALFORMED;
        codepoint = codepoint << 6 | (byte(i) & 0x3Fu);
    }
    return {codepoint, length};
}

struct Font::Face {
    stbtt_fontinfo info{};
    int capital = 0; ///< a capital's height, in the font's own units

    [[nodiscard]] float scale(float size) const { return stbtt_ScaleForMappingEmToPixels(&info, size); }
};

Font::Font(std::span<const unsigned char> bytes) {
    auto face = std::make_shared<Face>();
    int left = 0, bottom = 0, right = 0;
    if (stbtt_InitFont(&face->info, bytes.data(), 0) == 0 ||
        stbtt_GetCodepointBox(&face->info, 'H', &left, &bottom, &right, &face->capital) == 0)
        throw std::logic_error("the embedded typeface does not read");
    face_ = std::move(face);
}

const Font& Font::regular() {
    static const Font font(AtkinsonHyperlegible_Regular);
    return font;
}

const Font& Font::bold() {
    static const Font font(AtkinsonHyperlegible_Bold);
    return font;
}

float Font::advance(char32_t from, char32_t to, float size) const {
    int width = 0, bearing = 0;
    stbtt_GetCodepointHMetrics(&face_->info, static_cast<int>(from), &width, &bearing);
    if (to != 0) width += stbtt_GetCodepointKernAdvance(&face_->info, static_cast<int>(from), static_cast<int>(to));
    return static_cast<float>(width) * face_->scale(size);
}

float Font::width(std::string_view text, float size) const {
    float pen = 0.0f;
    while (!text.empty()) {
        const Character at = firstCharacter(text);
        text.remove_prefix(at.bytes);
        pen += advance(at.codepoint, text.empty() ? 0 : firstCharacter(text).codepoint, size);
    }
    return pen;
}

float Font::capHeight(float size) const { return static_cast<float>(face_->capital) * face_->scale(size); }

std::size_t Font::fitting(std::string_view text, float room, float size) const {
    float pen = 0.0f;
    std::size_t taken = 0;
    while (taken < text.size()) {
        const Character at = firstCharacter(text.substr(taken));
        // The character on its own first: its kerning belongs to the next.
        if (pen + advance(at.codepoint, 0, size) > room) break;
        taken += at.bytes;
        if (taken < text.size()) pen += advance(at.codepoint, firstCharacter(text.substr(taken)).codepoint, size);
    }
    return taken;
}

std::string Font::clipped(std::string_view text, float room, float size) const {
    if (fitting(text, room, size) == text.size()) return std::string(text);
    const float left = room - width(ELLIPSIS, size);
    if (left < 0.0f) return {};
    std::string line(text.substr(0, fitting(text, left, size)));
    return line.append(ELLIPSIS);
}

std::string_view Font::ending(std::string_view text, float room, float size) const {
    while (!text.empty() && width(text, size) > room) text.remove_prefix(firstCharacter(text).bytes);
    return text;
}

std::vector<std::string> Font::wrapped(std::string_view text, float room, float size) const {
    std::vector<std::string> lines;
    while (true) {
        const std::size_t newline = text.find('\n');
        std::string_view paragraph = text.substr(0, newline);
        do {
            std::size_t cut = fitting(paragraph, room, size);
            std::size_t resume = cut;
            if (cut < paragraph.size()) {
                const std::size_t space = paragraph.rfind(' ', cut);
                if (space != std::string_view::npos && space != 0) {
                    cut = space;
                    resume = space + 1;
                } else if (cut == 0) {
                    cut = resume = firstCharacter(paragraph).bytes;
                }
            }
            lines.emplace_back(paragraph.substr(0, cut));
            paragraph.remove_prefix(resume);
        } while (!paragraph.empty());
        if (newline == std::string_view::npos) return lines;
        text.remove_prefix(newline + 1);
    }
}

GlyphPicture Font::picture(char32_t codepoint, float size) const {
    const float scale = face_->scale(size);
    const int character = static_cast<int>(codepoint);
    GlyphPicture picture;
    int right = 0, bottom = 0;
    stbtt_GetCodepointBitmapBox(&face_->info, character, scale, scale, &picture.left, &picture.top, &right, &bottom);
    picture.width = std::max(right - picture.left, 0);
    picture.height = std::max(bottom - picture.top, 0);
    if (picture.width == 0 || picture.height == 0) return picture;
    picture.coverage.resize(static_cast<std::size_t>(picture.width) * static_cast<std::size_t>(picture.height));
    stbtt_MakeCodepointBitmap(&face_->info, picture.coverage.data(), picture.width, picture.height, picture.width,
                              scale, scale, character);
    return picture;
}

} // namespace uta::client
