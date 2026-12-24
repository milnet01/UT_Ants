// UTA-0470: explosions, drawn on a real device.
//
// The wall is 200 units ahead of a default Camera. Where the test asks what a
// blast draws, the wall is PF_Unlit, so nothing but the blast can change it.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "device/DeviceFixture.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

using namespace uta::test::render;
using uta::urender::Blast;
using uta::urender::Camera;
using uta::urender::Config;
using uta::urender::Renderer;
using uta::urender::Shape;

namespace {

constexpr std::uint32_t SIZE = 64;
constexpr std::uint32_t MIDDLE = SIZE / 2;
/// Odd channels throughout: bc7Solid needs one parity across all four.
constexpr Rgba WALL{61, 61, 61, 255};
constexpr Rgba BRIGHT{201, 201, 201, 255}; ///< smoke is dark, so it shows against this

Config frame() {
    Config config;
    config.width = SIZE;
    config.height = SIZE;
    config.linearOutput = true;
    return config;
}

uta::ubundle::Bundle wall(std::uint32_t polyFlags, const Rgba& colour = WALL) {
    uta::ubundle::Geometry geometry;
    addSquare(geometry, 200, 0, 0, 400, "wall", polyFlags);
    uta::ubundle::Bundle bundle = bundleOf(std::move(geometry));
    addSolidMaterial(bundle, "wall", colour);
    return bundle;
}

Blast blastAt(float x, float age, float radius) {
    Blast blast;
    blast.centre = {x, 0, 0};
    blast.age = age;
    blast.radius = radius;
    return blast;
}

std::vector<std::byte> drawn(Renderer& renderer, const uta::ubundle::Bundle& bundle, const std::vector<Blast>& blasts) {
    renderer.setBlasts(blasts);
    requireOk(renderer.draw(bundle, Camera{}));
    auto pixels = renderer.readback();
    if (!pixels.has_value()) FAIL(pixels.error().message());
    REQUIRE(pixels->size() == std::size_t{SIZE} * SIZE * 4);
    return std::move(*pixels);
}

Rgba centre(const std::vector<std::byte>& pixels) { return pixelAt(pixels, SIZE, MIDDLE, MIDDLE); }

} // namespace

TEST_CASE("UTA-0470: a fresh blast burns before the wall and is hidden behind it", "[device][blasts]") {
    removeDisplay();
    Renderer renderer = requireRenderer(frame());
    renderer.pinLightSeconds(0);
    const uta::ubundle::Bundle bundle = wall(PF_UNLIT);
    (void)drawn(renderer, bundle, {}); // the first frame is not comparable
    const std::vector<std::byte> none = drawn(renderer, bundle, {});
    REQUIRE(centre(none) == WALL);

    const Rgba fire = centre(drawn(renderer, bundle, {blastAt(120, 0.08f, 60)}));
    INFO("fire " << fire);
    CHECK(fire.r > WALL.r + 60);
    CHECK(fire.r > fire.b);

    CHECK(drawn(renderer, bundle, {blastAt(400, 0.08f, 60)}) == none);
}

TEST_CASE("UTA-0470: a blast past its time leaves the frame as it was", "[device][blasts]") {
    removeDisplay();
    Renderer renderer = requireRenderer(frame());
    renderer.pinLightSeconds(0);
    const uta::ubundle::Bundle bundle = wall(PF_UNLIT);
    (void)drawn(renderer, bundle, {});
    const std::vector<std::byte> none = drawn(renderer, bundle, {});
    const auto over = static_cast<float>(uta::urender::BLAST_SECONDS);
    CHECK(drawn(renderer, bundle, {blastAt(120, over, 60)}) == none);
    // And just before it, almost nothing is left: it fades rather than stops.
    const Rgba last = centre(drawn(renderer, bundle, {blastAt(120, over - 0.02f, 60)}));
    INFO("last " << last);
    CHECK(last.r >= WALL.r - 6);
    CHECK(last.r <= WALL.r + 6);
}

TEST_CASE("UTA-0470: late smoke darkens what is behind it", "[device][blasts]") {
    removeDisplay();
    Renderer renderer = requireRenderer(frame());
    renderer.pinLightSeconds(0);
    const Rgba smoke = centre(drawn(renderer, wall(PF_UNLIT, BRIGHT), {blastAt(120, 0.55f, 90)}));
    INFO("smoke " << smoke);
    CHECK(smoke.r < BRIGHT.r - 20);
}

TEST_CASE("UTA-0470: a blast lights the level and its flash goes out", "[device][blasts]") {
    // Behind the camera, so none of it is in view but its light.
    removeDisplay();
    Renderer renderer = requireRenderer(frame());
    renderer.pinLightSeconds(0);
    const uta::ubundle::Bundle bundle = wall(0);
    (void)drawn(renderer, bundle, {});
    const std::vector<std::byte> none = drawn(renderer, bundle, {});
    const Rgba lit = centre(drawn(renderer, bundle, {blastAt(-150, 0, 220)}));
    INFO("before " << centre(none) << " lit " << lit);
    CHECK(lit.r > centre(none).r + 10);
    CHECK(lit.r > lit.b);
    CHECK(drawn(renderer, bundle, {blastAt(-150, 0.6f, 220)}) == none);
}

TEST_CASE("UTA-0706: a flash lights a wall with no shadow chart once", "[device][blasts]") {
    // A wall with no chart is lit from its cluster, which must leave the flash
    // out: flashLight adds it to every surface. A PF_SpecialLit wall reads no
    // cluster, and with no special light in the level shows the flash alone.
    removeDisplay();
    Renderer renderer = requireRenderer(frame());
    renderer.pinLightSeconds(0);
    const uta::ubundle::Bundle bare = wall(0);
    const uta::ubundle::Bundle special = wall(PF_SPECIAL_LIT);

    const std::vector<Blast> behind = {blastAt(-150, 0, 220)};
    const Rgba once = centre(drawn(renderer, special, behind));
    const Rgba dark = centre(drawn(renderer, special, {}));
    const Rgba shown = centre(drawn(renderer, bare, behind));
    INFO("dark " << dark << " once " << once << " shown " << shown);
    REQUIRE(once.r > dark.r + 10);
    REQUIRE(once.r < 200); // room for twice the light to show
    CHECK(shown.r <= once.r + 1);
    CHECK(shown.r + 1 >= once.r);
}

TEST_CASE("UTA-0470: a dummy behind a blast does not paint over it", "[device][blasts]") {
    removeDisplay();
    Renderer renderer = requireRenderer(frame());
    renderer.pinLightSeconds(0);
    const uta::ubundle::Bundle bundle = wall(PF_UNLIT);
    Shape dummy;
    dummy.kind = Shape::Kind::Cylinder;
    dummy.a = {180, 0, 0};
    dummy.radius = 10;
    dummy.halfHeight = 40;
    dummy.colour = {0, 0, 1, 1};
    const std::vector<Shape> shapes{dummy};
    renderer.setShapes(shapes);
    const Rgba alone = centre(drawn(renderer, bundle, {}));
    REQUIRE(alone.b > 200);
    const Rgba covered = centre(drawn(renderer, bundle, {blastAt(110, 0.08f, 60)}));
    INFO("covered " << covered);
    CHECK(covered.r > 100);
}
