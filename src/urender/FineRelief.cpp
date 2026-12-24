// The shared fine relief -- FineRelief.h.

#include "urender/FineRelief.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace uta::urender {

namespace {

constexpr std::uint32_t SIZE = FINE_RELIEF_SIZE;

/// Bumps this many to a side, and how high each size of them stands: rough
/// plaster or cast metal, with no size that reads as a pattern.
struct Octave {
    std::uint32_t cells;
    double height;
};
constexpr std::array<Octave, 4> OCTAVES{{{16, 1.0}, {32, 0.6}, {64, 0.4}, {128, 0.25}}};
/// The normals' mean tilt, as the root mean square of x and y together.
constexpr double MEAN_TILT = 0.35;

/// 0 to 1, the same on every machine.
double hashed(std::uint32_t x, std::uint32_t y, std::uint32_t seed) noexcept {
    std::uint32_t h = x * 0x9E3779B1u ^ y * 0x85EBCA77u ^ seed * 0xC2B2AE3Du;
    h = (h ^ (h >> 15)) * 0x2C1B3C6Du;
    h = (h ^ (h >> 12)) * 0x297A2D39u;
    h ^= h >> 15;
    return static_cast<double>(h >> 8) / static_cast<double>(1u << 24);
}

/// The height field, which repeats every SIZE texels.
std::vector<double> heights() {
    std::vector<double> field(std::size_t{SIZE} * SIZE, 0.0);
    for (std::uint32_t o = 0; o < OCTAVES.size(); ++o) {
        const auto [cells, height] = OCTAVES[o];
        const std::uint32_t step = SIZE / cells;
        for (std::uint32_t y = 0; y < SIZE; ++y) {
            for (std::uint32_t x = 0; x < SIZE; ++x) {
                const std::uint32_t cx = x / step, cy = y / step;
                const std::uint32_t nx = (cx + 1) % cells, ny = (cy + 1) % cells;
                const auto eased = [step](std::uint32_t at) {
                    const double t = static_cast<double>(at % step) / step;
                    return t * t * (3.0 - 2.0 * t);
                };
                const double u = eased(x), v = eased(y);
                const double low = hashed(cx, cy, o) * (1.0 - u) + hashed(nx, cy, o) * u;
                const double high = hashed(cx, ny, o) * (1.0 - u) + hashed(nx, ny, o) * u;
                field[std::size_t{y} * SIZE + x] += height * (low * (1.0 - v) + high * v);
            }
        }
    }
    return field;
}

} // namespace

std::vector<std::byte> fineRelief() {
    const std::vector<double> field = heights();
    // Each texel's slope: umat's X is the height's descent along +u, its Y
    // along -v (scene.frag's perturbed).
    std::vector<std::array<double, 2>> level(field.size());
    double sum = 0;
    for (std::uint32_t y = 0; y < SIZE; ++y) {
        for (std::uint32_t x = 0; x < SIZE; ++x) {
            const auto at = [&](std::uint32_t px, std::uint32_t py) { return field[std::size_t{py % SIZE} * SIZE + px % SIZE]; };
            const std::array<double, 2> slope{at(x + SIZE - 1, y) - at(x + 1, y), at(x, y + 1) - at(x, y + SIZE - 1)};
            level[std::size_t{y} * SIZE + x] = slope;
            sum += slope[0] * slope[0] + slope[1] * slope[1];
        }
    }
    const double gain = MEAN_TILT / std::sqrt(sum / static_cast<double>(level.size()));
    for (std::array<double, 2>& tilt : level) {
        tilt = {tilt[0] * gain, tilt[1] * gain};
        // Never steeper than a normal can lie.
        const double steep = std::sqrt(tilt[0] * tilt[0] + tilt[1] * tilt[1]);
        if (steep > 0.9) tilt = {tilt[0] * 0.9 / steep, tilt[1] * 0.9 / steep};
    }

    std::vector<std::byte> bytes;
    for (std::uint32_t side = SIZE; side > 0; side /= 2) {
        for (const std::array<double, 2>& tilt : level)
            for (const double c : tilt)
                bytes.push_back(static_cast<std::byte>(std::clamp(std::lround(127.5 * c + 128.0), 0L, 255L)));
        const std::uint32_t half = side / 2;
        std::vector<std::array<double, 2>> next(std::size_t{half} * half);
        for (std::uint32_t y = 0; y < half; ++y)
            for (std::uint32_t x = 0; x < half; ++x)
                for (std::size_t c = 0; c < 2; ++c)
                    next[std::size_t{y} * half + x][c] =
                        (level[std::size_t{2 * y} * side + 2 * x][c] + level[std::size_t{2 * y} * side + 2 * x + 1][c]
                         + level[std::size_t{2 * y + 1} * side + 2 * x][c] + level[std::size_t{2 * y + 1} * side + 2 * x + 1][c]) / 4.0;
        level = std::move(next);
    }
    return bytes;
}

} // namespace uta::urender
