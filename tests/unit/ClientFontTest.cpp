// apps/ut-ants/Font.h -- UTA-0184.

#include "ut-ants/Font.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

using uta::client::firstCharacter;
using uta::client::Font;
using uta::client::GlyphPicture;
using uta::client::MALFORMED_CHARACTER;

namespace {

constexpr float SIZE = 40.0f;

} // namespace

TEST_CASE("UTA-0184: text is read a character at a time, and a bad byte takes one", "[client]") {
    CHECK(firstCharacter("ab").codepoint == U'a');
    CHECK(firstCharacter("\xC3\xA9z").codepoint == 0xE9); // an e with an acute accent
    CHECK(firstCharacter("\xC3\xA9z").bytes == 2);
    CHECK(firstCharacter("\xE2\x82\xAC").codepoint == 0x20AC); // the euro sign
    CHECK(firstCharacter("\xF0\x9F\x98\x80").codepoint == 0x1F600); // an emoji
    // A continuation with no lead, a lead with no continuation, one cut short,
    // and a byte that starts nothing.
    for (const std::string_view bad : {"\x80z", "\xC3z", "\xE2\x82", "\xFFz"}) {
        CHECK(firstCharacter(bad).codepoint == MALFORMED_CHARACTER);
        CHECK(firstCharacter(bad).bytes == 1);
    }
}

TEST_CASE("UTA-0184: a line is as wide as its characters, and grows with the size", "[client]") {
    const Font& font = Font::regular();
    CHECK(font.width("", SIZE) == 0.0f);
    CHECK(font.width("W", SIZE) > font.width("i", SIZE) * 1.5f); // a real typeface, not a grid
    CHECK(font.width("DM-Deck16", SIZE) > font.width("DM-Deck1", SIZE));
    const float twice = font.width("DM-Deck16", SIZE * 2.0f) / font.width("DM-Deck16", SIZE);
    CHECK(twice > 1.999f);
    CHECK(twice < 2.001f);
}

TEST_CASE("UTA-0184: a line that does not fit ends in an ellipsis inside its room", "[client]") {
    const Font& font = Font::regular();
    const std::string name = "MH-ValleyOfHell-V13-FinalEdition";
    CHECK(font.clipped(name, font.width(name, SIZE) + 1.0f, SIZE) == name);
    const float room = font.width(name, SIZE) * 0.6f;
    const std::string cut = font.clipped(name, room, SIZE);
    CHECK(cut.ends_with("\xE2\x80\xA6"));
    CHECK(cut.starts_with("MH-Valley"));
    CHECK(font.width(cut, SIZE) <= room);
    CHECK(font.clipped(name, 1.0f, SIZE).empty());
}

TEST_CASE("UTA-0184: a field shows the end of a long value, never half a character", "[client]") {
    const Font& font = Font::regular();
    const std::string value = "caf\xC3\xA9 caf\xC3\xA9 caf\xC3\xA9";
    CHECK(font.ending(value, 10000.0f, SIZE) == value);
    const int whole = static_cast<int>(font.width(value, SIZE));
    for (int room = 0; room < whole; room += 3) {
        const std::string_view shown = font.ending(value, static_cast<float>(room), SIZE);
        CHECK(value.ends_with(shown));
        CHECK(font.width(shown, SIZE) <= static_cast<float>(room));
        CHECK((shown.empty() || firstCharacter(shown).codepoint != MALFORMED_CHARACTER));
    }
}

TEST_CASE("UTA-0184: text wraps at newlines and between words, and loses none", "[client]") {
    const Font& font = Font::regular();
    CHECK(font.wrapped("", 100.0f, SIZE) == std::vector<std::string>{""});
    CHECK(font.wrapped("a\n\nb\n", 1000.0f, SIZE) == std::vector<std::string>{"a", "", "b", ""});
    const float twoWords = font.width("one two", SIZE);
    CHECK(font.wrapped("one two three", twoWords + 0.5f, SIZE) == std::vector<std::string>{"one two", "three"});

    // A word wider than the room is cut, and room for no character still moves on.
    std::string joined;
    for (const std::string& line : font.wrapped("abcdefghij", font.width("abcd", SIZE), SIZE)) {
        CHECK(font.width(line, SIZE) <= font.width("abcd", SIZE) + 0.5f);
        joined += line;
    }
    CHECK(joined == "abcdefghij");
    CHECK(font.wrapped("abc", 0.0f, SIZE) == std::vector<std::string>{"a", "b", "c"});
}

TEST_CASE("UTA-0184: a letter is drawn above the baseline, as tall as it is said to be", "[client]") {
    for (const Font* const font : {&Font::regular(), &Font::bold()}) {
        const GlyphPicture letter = font->picture(U'H', SIZE);
        REQUIRE(letter.width > 0);
        REQUIRE(letter.coverage.size() ==
                static_cast<std::size_t>(letter.width) * static_cast<std::size_t>(letter.height));
        CHECK(letter.top + letter.height == 0);
        CHECK(static_cast<float>(letter.height) >= font->capHeight(SIZE));
        CHECK(static_cast<float>(letter.height) < font->capHeight(SIZE) + 1.0f);
        CHECK(std::ranges::max(letter.coverage) == 255);
        CHECK(font->picture(U' ', SIZE).coverage.empty());
    }
}
