// UTA-0286: fire textures move -- docs/specs/UTA-0286-replayed-fire-textures.md
// SS 4.4, INV-7.
//
// EACH FRAME IS A FRESH RENDERER'S FIRST, as RenderLiquidsTest's are, so two
// draws at one time can be compared byte for byte.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "device/DeviceFixture.h"

#include "urender/Device.h"
#include "urender/Materials.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

using namespace uta::test::render;
using uta::ubundle::FireLook;
using uta::urender::Camera;
using uta::urender::Config;
using uta::urender::Renderer;
using uta::urender::Tier;

namespace {

constexpr std::uint32_t WIDTH = 128;
constexpr std::uint32_t HEIGHT = 128;
constexpr float HALF = 60;
constexpr double PINNED = 1.0;
constexpr std::uint8_t SPARKLE = 1;

/// A 32x32 fire whose palette is a grey ramp, with one Sparkle spark in the
/// middle scattering full heat over the whole field.
FireLook sparkling() {
    FireLook look;
    look.size = {32, 32};
    look.renderHeat = 240;
    for (std::size_t i = 0; i < look.palette.size(); ++i) {
        const auto v = static_cast<std::uint8_t>(i);
        look.palette[i] = {v, v, v};
    }
    look.sparks.push_back({.type = SPARKLE, .heat = 255, .x = 16, .y = 16, .byteA = 32, .byteB = 32});
    return look;
}

/// An unlit square at x = 100 wearing material "fire", with the look or not.
/// Its maps are a solid colour, as the bake's still would be.
uta::ubundle::Bundle fireSquare(std::optional<FireLook> look) {
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 100, 0, 0, HALF, "fire", PF_UNLIT);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "fire", Rgba{255, 255, 255, 255});
    (*bundle.materials)[0].fire = std::move(look);
    return bundle;
}

/// The colour frame of `bundle` at light time `seconds`, from a fresh renderer.
std::vector<std::byte> frameAt(const uta::ubundle::Bundle& bundle, double seconds) {
    Config config;
    config.width = WIDTH;
    config.height = HEIGHT;
    config.linearOutput = true;
    config.tier = Tier::Low;
    config.hazeScale = 0;
    Renderer renderer = requireRenderer(config);
    renderer.pinLightSeconds(seconds);
    requireOk(renderer.draw(bundle, Camera{}));
    auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    return std::move(*pixels);
}

/// How many pixels differ between two frames.
std::size_t changed(const std::vector<std::byte>& a, const std::vector<std::byte>& b) {
    REQUIRE(a.size() == b.size());
    std::size_t count = 0;
    for (std::size_t i = 0; i < a.size(); i += 4)
        count += a[i] != b[i] || a[i + 1] != b[i + 1] || a[i + 2] != b[i + 2];
    return count;
}

} // namespace

TEST_CASE("UTA-0286 INV-7: a fire material is still at one pinned time and moves at another", "[device][fire]") {
    removeDisplay();
    const uta::ubundle::Bundle fire = fireSquare(sparkling());
    const std::vector<std::byte> first = frameAt(fire, PINNED);
    CHECK(changed(first, frameAt(fire, PINNED)) == 0);
    const std::size_t moved = changed(first, frameAt(fire, PINNED + 0.5));
    INFO("pixels changed in half a second " << moved);
    CHECK(moved * 100 >= std::size_t{WIDTH} * HEIGHT); // at least 1% of the frame

    // The same material with no look draws its maps, which do not move.
    const uta::ubundle::Bundle plain = fireSquare(std::nullopt);
    CHECK(changed(frameAt(plain, PINNED), frameAt(plain, PINNED + 0.5)) == 0);
}

TEST_CASE("UTA-0401: a fire material uploads its replayed picture in place of its still's maps", "[device][fire]") {
    removeDisplay();
    const auto gpu = requireGpu();
    const auto texturesOf = [&](const uta::ubundle::Bundle& bundle) {
        auto set = uta::urender::MaterialSet::upload(*gpu, bundle, false);
        if (!set.has_value()) FAIL(set.error().message());
        return set->textures().size();
    };
    // The plain material uploads its base map; the fire material draws its
    // picture instead, so its still's base map is not uploaded beside it.
    CHECK(texturesOf(fireSquare(sparkling())) == texturesOf(fireSquare(std::nullopt)));

    // And the texture in the still's place is the replay's picture: the fire
    // look's size, in fireSource's format. A count alone passes with the
    // still's map uploaded and the picture left out.
    const auto picturesOf = [&](const uta::ubundle::Bundle& bundle) {
        auto set = uta::urender::MaterialSet::upload(*gpu, bundle, false);
        if (!set.has_value()) FAIL(set.error().message());
        return std::ranges::count_if(set->textures(), [](const uta::urender::Image& texture) {
            return texture.desc().format == VK_FORMAT_R8G8B8A8_SRGB && texture.desc().width == 32
                   && texture.desc().height == 32;
        });
    };
    CHECK(picturesOf(fireSquare(sparkling())) == 1);
    CHECK(picturesOf(fireSquare(std::nullopt)) == 0);
}

TEST_CASE("UTA-0545: a fire look with a side of 0 or past the format's limit is refused at upload", "[device][fire]") {
    // ubundle::read refuses such a look; a bundle built in memory skips read.
    removeDisplay();
    const auto gpu = requireGpu();
    constexpr auto PAST = static_cast<std::uint16_t>(uta::ubundle::FIRE_SIZE_MAX + 1);
    for (const std::array<std::uint16_t, 2> size :
         {std::array<std::uint16_t, 2>{0, 32}, std::array<std::uint16_t, 2>{32, 0},
          std::array<std::uint16_t, 2>{PAST, 32}, std::array<std::uint16_t, 2>{32, PAST}}) {
        CAPTURE(size[0], size[1]);
        FireLook look = sparkling();
        look.size = size;
        const auto set = uta::urender::MaterialSet::upload(*gpu, fireSquare(look), false);
        REQUIRE_FALSE(set.has_value());
        CHECK(set.error().code() == uta::ErrorCode::InvalidArgument);
        CHECK_THAT(std::string(set.error().message()), Catch::Matchers::ContainsSubstring("fire look"));
    }
    FireLook widest = sparkling();
    widest.size = {uta::ubundle::FIRE_SIZE_MAX, 1};
    widest.sparks.clear();
    CHECK(uta::urender::MaterialSet::upload(*gpu, fireSquare(widest), false).has_value());
}
