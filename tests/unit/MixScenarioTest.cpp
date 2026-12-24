// ut-mix's flak-announcer scenario on a fake install --
// docs/specs/UTA-0056-audio-mixer.md SS 4.7 and SS 6.
//
// The install is three sounds in two packages, built by BakeFixture.h's
// soundPackage, each a 48000 Hz mono WAV so a clip's frames are output frames.
//
// NO TEST NAME CONTAINS A COMMA. Catch2 treats one as a filter separator.

#include "BakeFixture.h"

#include "ut-mix/Scenario.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using uta::test::bake::SoundSpec;
using uta::test::bake::TempDir;
using uta::test::bake::soundPackage;

namespace {

void put(std::vector<std::uint8_t>& out, const char* tag) {
    for (const char* c = tag; *c != 0; ++c) out.push_back(static_cast<std::uint8_t>(*c));
}

void putLe(std::vector<std::uint8_t>& out, std::uint32_t value, int width) {
    for (int i = 0; i < width; ++i) out.push_back(static_cast<std::uint8_t>(value >> (8 * i) & 0xffu));
}

/// A 16-bit mono PCM WAV at 48000 Hz of `frames` samples, each 1000.
std::vector<std::uint8_t> wav(std::uint32_t frames) {
    constexpr std::uint32_t RATE = 48000;
    std::vector<std::uint8_t> out;
    put(out, "RIFF");
    putLe(out, 36 + frames * 2, 4);
    put(out, "WAVEfmt ");
    putLe(out, 16, 4);
    putLe(out, 1, 2); // PCM
    putLe(out, 1, 2); // mono
    putLe(out, RATE, 4);
    putLe(out, RATE * 2, 4);
    putLe(out, 2, 2);
    putLe(out, 16, 2);
    put(out, "data");
    putLe(out, frames * 2, 4);
    for (std::uint32_t i = 0; i < frames; ++i) putLe(out, 1000, 2);
    return out;
}

void writeFile(const fs::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

/// An install holding the scenario's three sounds, the announcer's line
/// `speechFrames` long. The weapons' sounds last a second, so they still play
/// under the line and the margin has something to measure against.
void writeInstall(const fs::path& root, std::uint32_t speechFrames) {
    fs::create_directories(root / "Sounds");
    writeFile(root / "Sounds" / "UnrealShare.uax",
              soundPackage({SoundSpec{"shot1", "", wav(48000)}, SoundSpec{"Chunkhit1", "", wav(48000)}}));
    writeFile(root / "Sounds" / "Announcer.uax", soundPackage({SoundSpec{"cd5min", "", wav(speechFrames)}}));
}

std::optional<uta::Result<uta::tools::mix::Rendered>> render(std::uint32_t speechFrames) {
    const TempDir dir;
    writeInstall(dir.path(), speechFrames);
    std::optional<uta::Result<uta::tools::mix::Rendered>> rendered;
    CHECK_NOTHROW(rendered.emplace(uta::tools::mix::renderFlakAnnouncer(dir.path(), {})));
    return rendered;
}

} // namespace

TEST_CASE("UTA-0555: a speech line no longer than the duck's attack is refused", "[ut-mix]") {
    // 2400 frames is the 50 ms attack exactly: no frame is left to measure.
    for (const std::uint32_t frames : {100u, 2400u}) {
        const auto rendered = render(frames);
        REQUIRE(rendered.has_value());
        REQUIRE_FALSE(rendered->has_value());
        CHECK_THAT(std::string(rendered->error().message()), Catch::Matchers::ContainsSubstring("cd5min"));
    }
}

TEST_CASE("UTA-0716: the Sounds folder and packages match in any case", "[ut-mix]") {
    const TempDir dir;
    writeInstall(dir.path(), 2401);
    const fs::path sounds = dir.path() / "sounds";
    fs::rename(dir.path() / "Sounds", sounds);
    fs::rename(sounds / "UnrealShare.uax", sounds / "unrealshare.uax");
    CHECK(uta::tools::mix::renderFlakAnnouncer(dir.path(), {}).has_value());
}

TEST_CASE("UTA-0555: a speech line one frame past the attack is measured", "[ut-mix]") {
    const auto rendered = render(2401);
    REQUIRE(rendered.has_value());
    REQUIRE(rendered->has_value());
    CHECK(std::isfinite((*rendered)->figures.speechMarginDb));
}
