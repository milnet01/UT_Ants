// UTA-0016: the ut-ants command line. apps/ut-ants/Cli.cpp is compiled into
// this binary, so it is tested without a window.
//
// NO TEST NAME CONTAINS A COMMA -- BakeCliTest.cpp says why.

#include "ut-ants/Cli.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using uta::client::Options;

namespace {

struct Parsed {
    std::optional<Options> options;
    std::string err;
};

Parsed parse(const std::vector<std::string_view>& args) {
    std::ostringstream err;
    Parsed parsed;
    parsed.options = uta::client::parseArguments(args, err);
    parsed.err = err.str();
    return parsed;
}

} // namespace

TEST_CASE("UTA-0016: ut-ants takes an install and then a bundle", "[client]") {
    const Parsed parsed = parse({"/games/UT", "bakes/map.utab"});
    REQUIRE(parsed.options.has_value());
    CHECK(parsed.options->install == std::filesystem::path("/games/UT"));
    CHECK(parsed.options->bundle == std::filesystem::path("bakes/map.utab"));
    CHECK_FALSE(parsed.options->frames.has_value());
    CHECK_FALSE(parsed.options->validation);
    CHECK_FALSE(parsed.options->windowed);
    CHECK_FALSE(parsed.options->showMissing);
    CHECK_FALSE(parsed.options->help);
    CHECK(parsed.options->gamepads);
}

TEST_CASE("UTA-0474: --no-gamepad asks for a run that opens no gamepad", "[client]") {
    const Parsed parsed = parse({"/games/UT", "map.utab", "--no-gamepad"});
    REQUIRE(parsed.options.has_value());
    CHECK_FALSE(parsed.options->gamepads);
}

TEST_CASE("UTA-0177: --show-missing draws a material the bake could not make in magenta", "[client]") {
    const Parsed parsed = parse({"/games/UT", "map.utab", "--show-missing"});
    REQUIRE(parsed.options.has_value());
    CHECK(parsed.options->showMissing);
}

TEST_CASE("UTA-0153: --windowed asks for a window instead of fullscreen", "[client]") {
    const Parsed parsed = parse({"/games/UT", "map.utab", "--windowed"});
    REQUIRE(parsed.options.has_value());
    CHECK(parsed.options->windowed);
    CHECK(parsed.options->bundle == std::filesystem::path("map.utab"));
}

TEST_CASE("UTA-0016: options may come before or after the two paths", "[client]") {
    const Parsed parsed = parse({"/games/UT", "--frames", "120", "map.utab", "--validation"});
    REQUIRE(parsed.options.has_value());
    CHECK(parsed.options->bundle == std::filesystem::path("map.utab"));
    CHECK(parsed.options->frames == 120u);
    CHECK(parsed.options->validation);
}

TEST_CASE("UTA-0016: --frames takes a whole number above zero", "[client]") {
    for (const std::string_view bad : {"0", "-1", "3x", "", "seven", "99999999999"}) {
        INFO("--frames " << bad);
        const Parsed parsed = parse({"--frames", bad, "/games/UT", "map.utab"});
        CHECK_FALSE(parsed.options.has_value());
        CHECK(parsed.err.find("--frames") != std::string::npos);
    }
    CHECK_FALSE(parse({"/games/UT", "map.utab", "--frames"}).options.has_value());
    CHECK_FALSE(parse({"--frames", "2", "--frames", "3", "/games/UT", "map.utab"}).options.has_value());
}

TEST_CASE("UTA-0357: --fov opens at that field of view - in UT99's degrees", "[client]") {
    const Parsed plain = parse({"/games/UT", "map.utab"});
    REQUIRE(plain.options.has_value());
    CHECK_FALSE(plain.options->fov.has_value());
    const Parsed parsed = parse({"--fov", "100.5", "/games/UT", "map.utab"});
    REQUIRE(parsed.options.has_value());
    CHECK(parsed.options->fov == 100.5);
    for (const std::string_view bad : {"", "wide", "100x", "0", "-90", "500", "nan"}) {
        INFO("--fov " << bad);
        const Parsed refused = parse({"--fov", bad, "/games/UT", "map.utab"});
        CHECK_FALSE(refused.options.has_value());
        CHECK(refused.err.find("--fov") != std::string::npos);
    }
    CHECK_FALSE(parse({"/games/UT", "map.utab", "--fov"}).options.has_value());
    CHECK_FALSE(parse({"--fov", "90", "--fov", "100", "/games/UT", "map.utab"}).options.has_value());
}

TEST_CASE("UTA-0170: an install alone opens the map launcher", "[client]") {
    const Parsed parsed = parse({"--windowed", "/games/UT", "--tier", "low"});
    REQUIRE(parsed.options.has_value());
    CHECK(parsed.options->install == std::filesystem::path("/games/UT"));
    CHECK(parsed.options->bundle.empty());
    CHECK(parsed.options->windowed);
    CHECK(parsed.options->tier == uta::urender::Tier::Low);
}

TEST_CASE("UTA-0170: the launcher refuses --frames", "[client]") {
    const Parsed parsed = parse({"--frames", "10", "/games/UT"});
    CHECK_FALSE(parsed.options.has_value());
    CHECK(parsed.err.find("--frames") != std::string::npos);
}

TEST_CASE("UTA-0016: ut-ants refuses no paths or more than two", "[client]") {
    CHECK_FALSE(parse({}).options.has_value());
    CHECK_FALSE(parse({"/games/UT", "a.utab", "b.utab"}).options.has_value());
    const Parsed unknown = parse({"--fly", "/games/UT", "map.utab"});
    CHECK_FALSE(unknown.options.has_value());
    CHECK(unknown.err.find("--fly") != std::string::npos);
}

TEST_CASE("UTA-0051: --tier takes a tier name and nothing else", "[client]") {
    const Parsed high = parse({"--tier", "high", "/games/UT", "map.utab"});
    REQUIRE(high.options.has_value());
    CHECK(high.options->tier == uta::urender::Tier::High);
    const Parsed plain = parse({"/games/UT", "map.utab"});
    REQUIRE(plain.options.has_value());
    CHECK(plain.options->tier == std::nullopt);
    const Parsed ultra = parse({"--tier", "ULTRA", "/games/UT", "map.utab"});
    REQUIRE(ultra.options.has_value());
    CHECK(ultra.options->tier == uta::urender::Tier::Ultra);

    const Parsed unknown = parse({"--tier", "max", "/games/UT", "map.utab"});
    CHECK_FALSE(unknown.options.has_value());
    CHECK(unknown.err.find("--tier") != std::string::npos);
    CHECK_FALSE(parse({"/games/UT", "map.utab", "--tier"}).options.has_value());
    CHECK_FALSE(parse({"--tier", "low", "--tier", "low", "/games/UT", "map.utab"}).options.has_value());
}

TEST_CASE("UTA-0016: --help needs no paths", "[client]") {
    const Parsed parsed = parse({"--help"});
    REQUIRE(parsed.options.has_value());
    CHECK(parsed.options->help);
}

TEST_CASE("UTA-0378: --help says UT Ants holds none of Epic's content", "[client]") {
    std::ostringstream out;
    uta::client::usage(out);
    std::string said = out.str();
    std::ranges::replace(said, '\n', ' ');
    CHECK(said.find("We do not condone piracy. UT Ants includes none of Epic's content: it needs your own "
                         "copy of Unreal Tournament. Unreal Tournament is a trademark of Epic Games. UT Ants is "
                         "not affiliated with or endorsed by Epic Games.") != std::string::npos);
}

TEST_CASE("UTA-0190: --notes names the file a pose line goes to", "[client]") {
    const Parsed parsed = parse({"--notes", "/state/map-notes/MH-A.txt", "/games/UT", "map.utab"});
    REQUIRE(parsed.options.has_value());
    CHECK(parsed.options->notes == std::filesystem::path("/state/map-notes/MH-A.txt"));
    const Parsed plain = parse({"/games/UT", "map.utab"});
    REQUIRE(plain.options.has_value());
    CHECK(plain.options->notes.empty());

    CHECK_FALSE(parse({"/games/UT", "map.utab", "--notes"}).options.has_value());
    CHECK_FALSE(parse({"--notes", "a.txt", "--notes", "b.txt", "/games/UT", "map.utab"}).options.has_value());
}

TEST_CASE("UTA-0191: --baker-version records the baker for the bundle", "[client]") {
    const Parsed parsed = parse({"--baker-version", "r88", "/games/UT", "map.utab"});
    REQUIRE(parsed.options.has_value());
    CHECK(parsed.options->bakerVersion == "r88");
    const Parsed plain = parse({"/games/UT", "map.utab"});
    REQUIRE(plain.options.has_value());
    CHECK(plain.options->bakerVersion.empty());
}

TEST_CASE("UTA-0372: an empty --baker-version is refused - so a second is seen", "[client]") {
    const char* const needsValue = "ut-ants: --baker-version needs a value\n";
    CHECK(parse({"--baker-version", "", "/games/UT", "map.utab"}).err == needsValue);
    CHECK(parse({"--baker-version", "", "--baker-version", "r1", "/games/UT", "map.utab"}).err == needsValue);
    CHECK(parse({"--baker-version", "r1", "--baker-version", "r2", "/games/UT", "map.utab"}).err
          == "ut-ants: --baker-version is given twice\n");
    // The launcher refuses it, and for its own reason.
    const Parsed launcher = parse({"--baker-version", "r1", "/games/UT"});
    CHECK_FALSE(launcher.options.has_value());
    CHECK(launcher.err == "ut-ants: --baker-version needs a bundle; it describes the one being opened\n");
}

TEST_CASE("UTA-0067: --commands names one script - and needs a bundle", "[client]") {
    const Parsed parsed = parse({"--commands", "-", "/games/UT", "map.utab"});
    REQUIRE(parsed.options.has_value());
    CHECK(parsed.options->commands == std::filesystem::path("-"));
    const Parsed plain = parse({"/games/UT", "map.utab"});
    REQUIRE(plain.options.has_value());
    CHECK(plain.options->commands.empty());
    CHECK_FALSE(parse({"/games/UT", "map.utab", "--commands"}).options.has_value());
    CHECK_FALSE(parse({"--commands", "a", "--commands", "b", "/games/UT", "map.utab"}).options.has_value());
    const Parsed launcher = parse({"--commands", "a.txt", "/games/UT"});
    CHECK_FALSE(launcher.options.has_value());
    CHECK(launcher.err.find("--commands") != std::string::npos);
    // The launcher's viewer gets its own, not this run's.
    const std::vector<std::string> inherited = uta::client::inheritedArguments(*parsed.options);
    CHECK(std::ranges::find(inherited, "--commands") == inherited.end());
}

TEST_CASE("UTA-0716: an empty install or bundle is refused", "[client]") {
    CHECK_FALSE(parse({"/games/UT", ""}).options.has_value());
    CHECK_FALSE(parse({"", "map.utab"}).options.has_value());
}

TEST_CASE("UTA-0190: the launcher refuses --notes", "[client]") {
    const Parsed parsed = parse({"--notes", "a.txt", "/games/UT"});
    CHECK_FALSE(parsed.options.has_value());
    CHECK(parsed.err.find("--notes") != std::string::npos);
}

TEST_CASE("UTA-0422: the launcher's viewer inherits every option it is given", "[client]") {
    // The launcher passes these on to the viewer it starts. Each is set away
    // from its default, so an option the conversion drops reads back as unset.
    Options given;
    given.validation = true;
    given.showMissing = true;
    given.addedLamps = false;
    given.landingMarker = false; // UTA-0021
    given.takeOffPitch = false;
    given.eyeAdaptation = false; // UTA-0300
    given.coyoteTime = true; // UTA-0022
    given.mantle = true;
    given.highStep = true;
    given.landingDamage = false; // UTA-0108
    given.windowed = true;
    given.gamepads = false; // UTA-0474
    given.tier = uta::urender::Tier::Medium;
    given.fov = 72.5;
    given.weapons = "/sets/super.weapons"; // UTA-0704

    std::vector<std::string> args = uta::client::inheritedArguments(given);
    args.emplace_back("/games/UT");
    args.emplace_back("map.utab");
    const std::vector<std::string_view> views(args.begin(), args.end());
    const Parsed parsed = parse(views);
    REQUIRE(parsed.options.has_value());
    CHECK(parsed.options->validation);
    CHECK(parsed.options->showMissing);
    CHECK_FALSE(parsed.options->addedLamps);
    CHECK_FALSE(parsed.options->landingMarker);
    CHECK_FALSE(parsed.options->takeOffPitch);
    CHECK_FALSE(parsed.options->eyeAdaptation);
    CHECK(parsed.options->coyoteTime);
    CHECK(parsed.options->mantle);
    CHECK(parsed.options->highStep);
    CHECK_FALSE(parsed.options->landingDamage);
    CHECK(parsed.options->windowed);
    CHECK_FALSE(parsed.options->gamepads);
    CHECK(parsed.options->tier == uta::urender::Tier::Medium);
    CHECK(parsed.options->fov == 72.5);
    CHECK(parsed.options->weapons == std::filesystem::path("/sets/super.weapons"));

    // Defaults pass nothing, so the viewer chooses as it would alone.
    CHECK(uta::client::inheritedArguments(Options{}).empty());
}

TEST_CASE("UTA-0478: --sounds names the weapon set's bundle and needs a map bundle", "[client]") {
    const auto parsed = parse({"--sounds", "/cache/sounds.utab", "/games/UT", "map.utab"});
    REQUIRE(parsed.options.has_value());
    CHECK(parsed.options->sounds == std::filesystem::path("/cache/sounds.utab"));
    const Parsed plain = parse({"/games/UT", "map.utab"});
    REQUIRE(plain.options.has_value());
    CHECK(plain.options->sounds.empty());

    CHECK_FALSE(parse({"/games/UT", "map.utab", "--sounds"}).options.has_value());
    CHECK_FALSE(parse({"--sounds", "", "/games/UT", "map.utab"}).options.has_value());
    CHECK_FALSE(parse({"--sounds", "a.utab", "--sounds", "b.utab", "/games/UT", "map.utab"}).options.has_value());
    CHECK_FALSE(parse({"--sounds", "a.utab", "/games/UT"}).options.has_value()); // the launcher passes its own
}

TEST_CASE("UTA-0704: --weapons names a weapon set, for a map or for the launcher", "[client]") {
    const Parsed map = parse({"--weapons", "super.weapons", "/games/UT", "map.utab"});
    REQUIRE(map.options.has_value());
    CHECK(map.options->weapons == std::filesystem::path("super.weapons"));
    CHECK(parse({"--weapons", "super.weapons", "/games/UT"}).options.has_value());
    CHECK_FALSE(parse({"/games/UT", "map.utab", "--weapons"}).options.has_value());
    CHECK_FALSE(parse({"--weapons", "", "/games/UT", "map.utab"}).options.has_value());
    CHECK_FALSE(parse({"--weapons", "a", "--weapons", "b", "/games/UT", "map.utab"}).options.has_value());
}
