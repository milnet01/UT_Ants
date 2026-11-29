// UTA-0067: the console -- docs/specs/UTA-0067-developer-console.md SS 5.
// Every command acts through a fake target that records what it was asked.

#include "ut-ants/Console.h"
#include "ut-ants/FlyCamera.h"
#include "ut-ants/Walker.h"

#include <catch2/catch_test_macros.hpp>

#include <sstream>
#include <string>
#include <vector>

namespace {

using uta::client::Console;
using uta::client::ConsoleTarget;
using uta::client::Pose;
using uta::client::Registry;
using uta::client::Reply;
using uta::client::Script;

class FakeTarget final : public ConsoleTarget {
public:
    std::vector<std::string> calls;
    std::string whereText = "1.00 2.00 3.00 0 0 0 90.00 zone none";

    std::expected<std::string, std::string> where() override {
        calls.push_back("where");
        return whereText;
    }
    double setFov(double degrees) override {
        calls.push_back("fov");
        return degrees;
    }
    void showFrameRate(bool on) override { calls.push_back(on ? "fps on" : "fps off"); }
    void setFlashlight(bool on) override { calls.push_back(on ? "flashlight on" : "flashlight off"); }
    std::expected<std::filesystem::path, std::string> capture() override {
        calls.push_back("capture");
        return std::unexpected(std::string("nothing drawn yet"));
    }
    void quit() override { calls.push_back("quit"); }
    std::expected<void, std::string> goTo(const Pose&) override {
        calls.push_back("goto");
        return {};
    }
    std::expected<void, std::string> setWalking(bool walking) override {
        calls.push_back(walking ? "walk" : "fly");
        return {};
    }
    std::expected<void, std::string> dropDummy() override {
        calls.push_back("dummy");
        return {};
    }
};

[[nodiscard]] std::string replyLine(const Registry& registry, std::string_view line, FakeTarget& target) {
    const std::vector<Reply> replies = registry.run(line, target);
    REQUIRE(replies.size() == 1);
    return replies[0].line();
}

} // namespace

TEST_CASE("UTA-0067 INV-1: one line, one reply", "[client][console]") {
    const Registry registry = uta::client::buildCommands();
    FakeTarget target;
    // A known command, an unknown one, wrong arguments, and a control byte.
    for (const std::string_view line : {"where", "frobnicate", "fov wide", "fps", "fo\x1bv 90", "capture"}) {
        const std::string reply = replyLine(registry, line, target);
        CHECK((reply.starts_with("ok ") || reply.starts_with("error ")));
        CHECK(reply.find('\n') == std::string::npos);
        CHECK(reply.find('\x1b') == std::string::npos);
    }
    // A detail carrying a line break still makes one line.
    target.whereText = "first\nsecond";
    CHECK(replyLine(registry, "where", target).find('\n') == std::string::npos);
    // Blank and comment lines write nothing.
    CHECK(registry.run("   ", target).empty());
    CHECK(registry.run("  # a note", target).empty());
    // help writes one line per command.
    CHECK(registry.run("help", target).size() == registry.commands().size());
    CHECK(replyLine(registry, "fov 100", target) == "ok fov: 100.00");
    CHECK(replyLine(registry, "CAPTURE", target) == "error capture: nothing drawn yet");
}

TEST_CASE("UTA-0067 INV-2: an unknown command changes nothing", "[client][console]") {
    const Registry registry = uta::client::buildCommands();
    FakeTarget target;
    CHECK(replyLine(registry, "frobnicate 1 2", target) == "error frobnicate: no such command");
    CHECK(target.calls.empty());
    CHECK(replyLine(registry, "fps maybe", target).starts_with("error fps: usage"));
    CHECK(target.calls.empty());
}

TEST_CASE("UTA-0067 INV-3: a player build has no dev commands", "[client][console]") {
    const Registry player = uta::client::playerCommands();
    FakeTarget target;
    for (const auto& command : player.commands()) CHECK(command.build == uta::client::CommandBuild::Player);
    for (const std::string_view name : {"goto", "walk", "fly", "dummy"}) CHECK(player.find(name) == nullptr);
    CHECK(replyLine(player, "goto 1 2 3 4 5", target) == "error goto: no such command");
    CHECK(target.calls.empty());
#if UTA_DEV_CONSOLE
    // The same names are there in a build that has them, so the absence above
    // is the build's and not a misspelling.
    const Registry built = uta::client::buildCommands();
    for (const std::string_view name : {"goto", "walk", "fly", "dummy"}) {
        REQUIRE(built.find(name) != nullptr);
        CHECK(built.find(name)->build == uta::client::CommandBuild::Dev);
        CHECK(built.find(name)->kind == uta::client::CommandClass::World);
    }
#endif
}

TEST_CASE("UTA-0067 INV-4: wait holds the script", "[client][console]") {
    const Registry registry = uta::client::buildCommands();
    FakeTarget target;
    Script script(uta::client::linesFeed({"fps on", "wait 2", "fps off", "flashlight on"}));
    std::ostringstream out;
    script.frame(registry, target, out); // frame 0: up to the wait
    CHECK(target.calls == std::vector<std::string>{"fps on"});
    script.frame(registry, target, out); // frame 1: still held
    CHECK(target.calls.size() == 1);
    script.frame(registry, target, out); // frame 2: two frames drawn since
    CHECK(target.calls == std::vector<std::string>{"fps on", "fps off", "flashlight on"});
    CHECK(out.str() == "ok fps: on\nok wait: 2 frames\nok fps: off\nok flashlight: on\n");
    CHECK_FALSE(script.failed());
}

TEST_CASE("UTA-0067 INV-5: a script's error fails the run", "[client][console]") {
    const Registry registry = uta::client::buildCommands();
    FakeTarget target;
    std::ostringstream out;
    // The error is not the last reply, so a run reading only that would pass.
    Script failing(uta::client::linesFeed({"frobnicate", "fps on"}));
    failing.frame(registry, target, out);
    CHECK(failing.failed());
    Script passing(uta::client::linesFeed({"fps on", "# a note", "", "flashlight off"}));
    passing.frame(registry, target, out);
    CHECK_FALSE(passing.failed());
}

TEST_CASE("UTA-0067 INV-6: typing does not move the player", "[client][console]") {
    using uta::uinput::Key;
    Console console;
    CHECK_FALSE(console.key(Key::W)); // closed: a letter goes on to Input
    CHECK_FALSE(console.key(Key::Escape)); // and Escape quits as before
    CHECK(console.key(Key::Grave));
    CHECK(console.isOpen());
    CHECK(console.key(Key::W)); // open: taken
    console.text("where`~");
    CHECK(console.key(Key::Return));
    CHECK(console.takeLine() == "where");
    CHECK_FALSE(console.takeLine().has_value());
    CHECK(console.key(Key::Escape)); // taken, so it does not quit
    CHECK_FALSE(console.isOpen());
    CHECK(console.key(Key::Grave));
    CHECK(console.key(Key::Grave)); // grave closes it too
    CHECK_FALSE(console.isOpen());
}

TEST_CASE("UTA-0067 INV-7: goto returns to where", "[client][console]") {
    constexpr std::uint32_t width = 2560, height = 1440;
    const auto wordsOf = [](const std::string& line) {
        std::vector<std::string_view> words;
        std::string_view rest = line;
        while (!rest.empty()) {
            const std::size_t space = rest.find(' ');
            words.push_back(rest.substr(0, space));
            rest = space == std::string_view::npos ? std::string_view{} : rest.substr(space + 1);
        }
        return words;
    };

    SECTION("flying") {
        uta::client::FlyCamera camera({1234.5f, -678.25f, 90.0f}, -2000, 30000);
        camera.setFov(105);
        const std::string line = uta::client::poseLine(camera.camera(width, height), width, height);
        const std::optional<Pose> pose = uta::client::parsePose(wordsOf(line));
        REQUIRE(pose.has_value());
        REQUIRE(pose->fov.has_value());
        uta::client::FlyCamera back(
            {static_cast<float>(pose->location[0]), static_cast<float>(pose->location[1]),
             static_cast<float>(pose->location[2])},
            pose->pitch, pose->yaw);
        back.setFov(*pose->fov);
        CHECK(uta::client::poseLine(back.camera(width, height), width, height) == line);
    }
    SECTION("walking") {
        const uta::client::Walker walker({500, 600, 700}, 1000, 16384);
        const std::string line = uta::client::poseLine(walker.view(90, width, height), width, height);
        const std::optional<Pose> pose = uta::client::parsePose(wordsOf(line));
        REQUIRE(pose.has_value());
        uta::client::Walker moved({-3000, 0, 0}, 0, 0);
        moved.placeEye(pose->location, pose->pitch, pose->yaw);
        CHECK(uta::client::poseLine(moved.view(90, width, height), width, height) == line);
    }
}
