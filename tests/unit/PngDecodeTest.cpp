// umat::decodePng -- docs/specs/UTA-0181-replacement-folder.md SS 4.3 and
// INV-5. Fixture PNGs are written with the vendored stb_image_write, which
// apps/ut-ants/Png.cpp instantiates in this binary.

#include "core/Error.h"
#include "umat/Png.h"

#include "stb_image_write.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <random>
#include <vector>

using uta::ErrorCode;
using uta::umat::decodePng;

namespace {

void collect(void* context, void* data, int size) {
    auto& out = *static_cast<std::vector<std::byte>*>(context);
    const auto* const bytes = static_cast<const std::byte*>(data);
    out.insert(out.end(), bytes, bytes + size);
}

/// A PNG of `width` x `height` with `channels` channels, every texel `texel`.
std::vector<std::byte> pngOf(int width, int height, int channels, std::vector<std::uint8_t> texel) {
    std::vector<std::uint8_t> pixels;
    for (int i = 0; i < width * height; ++i) pixels.insert(pixels.end(), texel.begin(), texel.end());
    std::vector<std::byte> out;
    REQUIRE(stbi_write_png_to_func(&collect, &out, width, height, channels, pixels.data(), width * channels) != 0);
    return out;
}

/// Writes `value` big-endian at `at`, as a PNG's IHDR fields are.
void putWord(std::vector<std::byte>& bytes, std::size_t at, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) bytes[at + i] = static_cast<std::byte>((value >> (24 - 8 * i)) & 0xFF);
}

} // namespace

TEST_CASE("UTA-0181: decodePng turns every colour type it is given into RGBA", "[umat][png]") {
    struct Case {
        int channels;
        std::vector<std::uint8_t> texel;
        std::array<std::uint8_t, 4> rgba;
    };
    const std::vector<Case> cases = {
        {1, {90}, {90, 90, 90, 255}},
        {2, {90, 40}, {90, 90, 90, 40}},
        {3, {10, 20, 30}, {10, 20, 30, 255}},
        {4, {10, 20, 30, 40}, {10, 20, 30, 40}},
    };
    for (const Case& c : cases) {
        INFO("channels " << c.channels);
        const auto image = decodePng(pngOf(3, 5, c.channels, c.texel));
        REQUIRE(image.has_value());
        CHECK(image->width == 3);
        CHECK(image->height == 5);
        CHECK(image->channels == 4);
        REQUIRE(image->pixels.size() == 3 * 5 * 4);
        for (std::size_t i = 0; i < image->pixels.size(); ++i)
            CHECK(std::to_integer<int>(image->pixels[i]) == c.rgba[i % 4]);
    }
}

TEST_CASE("UTA-0181 INV-5: decodePng refuses what is not a usable PNG", "[umat][png]") {
    const std::vector<std::byte> good = pngOf(4, 4, 4, {1, 2, 3, 4});

    SECTION("a header wider than the texture edge cap, before any pixel") {
        // IHDR's width is the word after the 8-byte signature, the 4-byte
        // length and the 4-byte type. The pixels left are far too few for
        // 16384 x 4, so only the size check can be what refuses it as
        // InvalidArgument; a decode attempt would fail as MalformedData.
        std::vector<std::byte> wide = good;
        putWord(wide, 16, 16384);
        const auto image = decodePng(wide);
        REQUIRE_FALSE(image.has_value());
        CHECK(image.error().code() == ErrorCode::InvalidArgument);
    }
    SECTION("UTA-0695: data unpacking to far more than the header's size needs") {
        // A megabyte of texels packed small, its header then saying 1 x 1. stb
        // checks no CRC, and takes surplus data for a picture of that size.
        std::vector<std::byte> bomb = pngOf(512, 512, 4, {0, 0, 0, 0});
        REQUIRE(bomb.size() < 100'000);
        REQUIRE(decodePng(bomb).has_value());
        putWord(bomb, 16, 1);
        putWord(bomb, 20, 1);
        const auto image = decodePng(bomb);
        REQUIRE_FALSE(image.has_value());
        CHECK(image.error().code() == ErrorCode::MalformedData);
        CHECK(image.error().message().find("unpacks to far more") != std::string_view::npos);
    }
    SECTION("a truncated file") {
        const std::vector<std::byte> cut(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(good.size() / 2));
        const auto image = decodePng(cut);
        REQUIRE_FALSE(image.has_value());
        CHECK(image.error().code() == ErrorCode::MalformedData);
    }
    SECTION("bytes that are not a PNG") {
        std::mt19937 random(181);
        std::vector<std::byte> noise(256);
        for (std::byte& b : noise) b = static_cast<std::byte>(random() & 0xFF);
        const auto image = decodePng(noise);
        REQUIRE_FALSE(image.has_value());
        CHECK(image.error().code() == ErrorCode::MalformedData);
    }
    SECTION("nothing at all") {
        const auto image = decodePng({});
        REQUIRE_FALSE(image.has_value());
        CHECK(image.error().code() == ErrorCode::MalformedData);
    }
}
