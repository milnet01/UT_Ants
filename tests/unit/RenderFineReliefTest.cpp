// UTA-0054: the shared fine relief's bytes.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "urender/FineRelief.h"
#include "urender/Tiers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

using Catch::Matchers::WithinAbs;
using uta::urender::FINE_RELIEF_MIPS;
using uta::urender::FINE_RELIEF_SIZE;
using uta::urender::fineRelief;

namespace {

double component(std::byte stored) { return (std::to_integer<int>(stored) - 128.0) / 127.5; }

/// The tilt of texel (x, y) of the largest mip.
std::array<double, 2> tiltAt(const std::vector<std::byte>& bytes, std::uint32_t x, std::uint32_t y) {
    const std::size_t at = 2 * (std::size_t{y} * FINE_RELIEF_SIZE + x);
    return {component(bytes[at]), component(bytes[at + 1])};
}

} // namespace

TEST_CASE("UTA-0054: the fine relief holds every mip and leans no way on the whole", "[urender][relief]") {
    const std::vector<std::byte> bytes = fineRelief();
    std::size_t expected = 0;
    for (std::uint32_t level = 0; level < FINE_RELIEF_MIPS; ++level)
        expected += 2 * std::size_t{FINE_RELIEF_SIZE >> level} * (FINE_RELIEF_SIZE >> level);
    REQUIRE((FINE_RELIEF_SIZE >> (FINE_RELIEF_MIPS - 1)) == 1);
    REQUIRE(bytes.size() == expected);

    double squares = 0;
    for (std::uint32_t y = 0; y < FINE_RELIEF_SIZE; ++y)
        for (std::uint32_t x = 0; x < FINE_RELIEF_SIZE; ++x) {
            const auto [u, v] = tiltAt(bytes, x, y);
            REQUIRE(u * u + v * v < 1);
            squares += u * u + v * v;
        }
    CHECK_THAT(std::sqrt(squares / (double{FINE_RELIEF_SIZE} * FINE_RELIEF_SIZE)), WithinAbs(0.35, 0.02));
    // The last mip is the mean of all: flat, so far away it changes nothing.
    CHECK_THAT(component(bytes[expected - 2]), WithinAbs(0, 0.005));
    CHECK_THAT(component(bytes[expected - 1]), WithinAbs(0, 0.005));
}

TEST_CASE("UTA-0054: the fine relief repeats with no seam", "[urender][relief]") {
    const std::vector<std::byte> bytes = fineRelief();
    // How steep it is at the picture's edge, against inside it: a seam is a step.
    double edge = 0, inside = 0;
    for (std::uint32_t y = 0; y < FINE_RELIEF_SIZE; ++y) {
        const auto steepness = [&](std::uint32_t a, std::uint32_t b) {
            return std::abs(tiltAt(bytes, a, y)[0]) + std::abs(tiltAt(bytes, b, y)[0]);
        };
        edge += steepness(FINE_RELIEF_SIZE - 1, 0);
        // The same place in the pattern: an edge of the largest bumps.
        inside += steepness(FINE_RELIEF_SIZE / 2 - 1, FINE_RELIEF_SIZE / 2);
    }
    CHECK(edge < 1.5 * inside);
}

TEST_CASE("UTA-0054: fine relief is drawn from Medium up", "[urender][relief]") {
    CHECK(uta::urender::minimumTier(uta::urender::Feature::FineRelief) == uta::urender::Tier::Medium);
}
