// What the device tier shares -- docs/specs/UTA-0014-vulkan-draw-path.md SS 7.
//
// A DEVICE TEST THAT FINDS NO DEVICE FAILS; IT NEVER SKIPS (SS 3 decision 6,
// INV-5). requireRenderer is the only way a test here gets a Renderer, and it
// fails the test with the refusal's own words. A test that drives the device
// itself gets its Gpu from requireGpu, under the same validation rules.

#pragma once

#include "ubundle/Bundle.h"
#include "urender/Device.h"
#include "urender/Renderer.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <ostream>
#include <span>
#include <string>
#include <vector>

namespace uta::test::render {

/// UT99's PolyFlags a fixture sets -- UTA-0014 SS 4.5.
/// UTA-0188 added PF_INVISIBLE: a fixture builds its bundle directly rather
/// than through ubake, so an invisible batch reaches the renderer here and the
/// guard that drops it can be graded.
inline constexpr std::uint32_t PF_INVISIBLE = 0x00000001u;
inline constexpr std::uint32_t PF_MASKED = 0x00000002u;
inline constexpr std::uint32_t PF_TRANSLUCENT = 0x00000004u;
inline constexpr std::uint32_t PF_NOT_SOLID = 0x00000008u;
inline constexpr std::uint32_t PF_MODULATED = 0x00000040u;
inline constexpr std::uint32_t PF_FAKE_BACKDROP = 0x00000080u;
inline constexpr std::uint32_t PF_TWO_SIDED = 0x00000100u;
inline constexpr std::uint32_t PF_NO_SMOOTH = 0x00000800u;
inline constexpr std::uint32_t PF_SPECIAL_LIT = 0x00100000u; // UTA-0438
inline constexpr std::uint32_t PF_UNLIT = 0x00400000u;
inline constexpr std::uint32_t PF_PORTAL = 0x04000000u;

/// Take DISPLAY and WAYLAND_DISPLAY out of this process's environment, so the
/// draw path is shown to need no display (INV-4).
void removeDisplay();

/// A renderer, or a FAILED test naming why there is none. UTA-0138: it runs
/// under the Vulkan validation layer, fails if the layer is not running, and
/// its next GPU submission fails once the layer has reported an error.
/// UTA-0722: it makes the surfaces' pipelines on demand, unless `upFront`, as
/// the game makes them.
[[nodiscard]] urender::Renderer requireRenderer(const urender::Config& config, bool upFront = false);

/// A bare Gpu for a test that drives the device itself, held to
/// requireRenderer's rules: validated, failing if the layer is not running,
/// and its next run() failing once the layer has reported an error.
[[nodiscard]] std::unique_ptr<urender::Gpu> requireGpu(bool shaderStatistics = false);

/// A Result<void> that must hold, failing the test with its message if not.
void requireOk(const Result<void>& result);

struct Rgba {
    std::uint8_t r = 0, g = 0, b = 0, a = 0;
    bool operator==(const Rgba&) const = default;
};
std::ostream& operator<<(std::ostream& out, const Rgba& pixel);

/// The pixel at (x, y) of a Colour readback `width` pixels wide.
[[nodiscard]] Rgba pixelAt(std::span<const std::byte> image, std::uint32_t width, std::uint32_t x,
                           std::uint32_t y);

/// Append a square batch to `geometry`: `half` units either side of (y, z),
/// on the plane x = `distance`, so a default Camera looking along +X sees it.
/// It faces the camera unless `facingAway`: its corners wind about its normal
/// as UTA-0109 SS 4.3 winds every GEOM polygon.
void addSquare(ubundle::Geometry& geometry, float distance, float y, float z, float half,
               const std::string& material, std::uint32_t polyFlags, bool facingAway = false);

/// A bundle holding `geometry` and nothing else.
[[nodiscard]] ubundle::Bundle bundleOf(ubundle::Geometry geometry);

/// One BC7 block, mode 6, every texel exactly `colour`.
///
/// Mode 6 stores each endpoint as seven bits per channel plus ONE p-bit shared
/// by all four channels, so an exact colour needs every channel odd or every
/// channel even. The helper REQUIREs that rather than rounding a channel.
[[nodiscard]] std::vector<std::byte> bc7Solid(const Rgba& colour);

/// One BC7 block, mode 6: `first` at every texel but those whose bit is set in
/// `secondTexels` (bit i is texel i, row by row), which are `second`. Texel 0
/// is always `first`. Each colour obeys bc7Solid's parity rule on its own.
[[nodiscard]] std::vector<std::byte> bc7TwoTone(const Rgba& first, const Rgba& second, std::uint16_t secondTexels);

/// Add material `id` to `bundle`: a MATS record, and a 4x4 BC7 base map of
/// `colour` named `<id>:base`, as UTA-0011 SS 4.10 names one.
void addSolidMaterial(ubundle::Bundle& bundle, const std::string& id, const Rgba& colour);

/// One BC5 block whose every texel stores `x` in red and `y` in green.
[[nodiscard]] std::vector<std::byte> bc5Solid(std::uint8_t x, std::uint8_t y);

/// Add material `id`: a solid `base` map and a solid normal map storing
/// `normalX` and `normalY` as umat encodes them (127.5 * c + 128).
void addNormalMappedMaterial(ubundle::Bundle& bundle, const std::string& id, const Rgba& base,
                             std::uint8_t normalX, std::uint8_t normalY);

/// Add material `id`: a solid `base` map and a solid `<id>:emit` map of `emit`.
void addEmissiveMaterial(ubundle::Bundle& bundle, const std::string& id, const Rgba& base, const Rgba& emit);

/// UTA-0292: an even field of bounced light, `value` on every face of a probe
/// at every lattice cell (spacing 128) within one spacing of the box `low` to
/// `high`. What a test once got from zone ambient, which no longer lights.
void addEvenProbes(ubundle::Bundle& bundle, std::array<float, 3> low, std::array<float, 3> high, float value);

/// A steady white light: LT_Steady, LE_None, full saturation.
[[nodiscard]] ubundle::Light steadyLight(std::array<float, 3> location, std::uint8_t brightness,
                                         std::uint8_t radius);

/// IEC 61966-2-1's encoding of linear `c`, as an 8-bit value.
[[nodiscard]] double srgbByte(double c);

/// UTA-0187: what scene.frag shows for `light` on a white lit surface, as an
/// 8-bit value -- the light through light.glsl's LIGHT_GAIN and
/// DISPLAY_LIGHT_POWER, mirrored here and changed with them.
[[nodiscard]] double litByte(double light);

/// UTA-0253: what scene.frag shows for bounced light `indirect` alone on a
/// white lit surface. A probe holds light as a surface shows it, so it is
/// added after the power and takes only LIGHT_GAIN's share of it.
[[nodiscard]] double bouncedByte(double indirect);

/// The two floats at (x, y) of a Velocity readback `width` pixels wide.
[[nodiscard]] std::array<float, 2> velocityAt(std::span<const std::byte> image, std::uint32_t width,
                                              std::uint32_t x, std::uint32_t y);

/// Sets an environment variable for one scope and restores it after -- the
/// shape tests/unit/CoreFileSystemTest.cpp uses for the same job.
class EnvScope {
public:
    EnvScope(const char* name, const char* value);
    ~EnvScope();
    EnvScope(const EnvScope&) = delete;
    EnvScope& operator=(const EnvScope&) = delete;

private:
    void set(const char* value);
    const char* name_;
    bool had_ = false;
    std::string previous_;
};

} // namespace uta::test::render
