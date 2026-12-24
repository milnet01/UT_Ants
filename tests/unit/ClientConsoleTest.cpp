// UTA-0067: the console -- docs/specs/UTA-0067-developer-console.md SS 5.
// Every command acts through a fake target that records what it was asked.

#include "ut-ants/Console.h"
#include "ut-ants/FlyCamera.h"
#include "ut-ants/Walker.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <format>
#include <sstream>
#include <string>
#include <thread>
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
    void hold(uta::uinput::Action, std::uint32_t frames) override { calls.push_back(std::format("hold {}", frames)); }
    void turn(double, double) override { calls.push_back("turn"); }
    std::expected<uta::client::StartList, std::string> starts() override {
        calls.push_back("starts");
        return uta::client::StartList{.placed = 3, .spawns = {{1, 2, 3, 16384}, {-4.5, 0, 7.25, 0}}};
    }
    std::expected<void, std::string> spawn(std::size_t index) override {
        calls.push_back(std::format("spawn {}", index));
        if (index >= 2) return std::unexpected(std::format("no spawn {}; there are 2", index));
        return {};
    }
    uta::client::BodyStatus status() override {
        calls.push_back("status");
        return {.physics = "walking", .speed = 399.6, .health = 100, .deaths = 1, .frameMilliseconds = 9.84};
    }
};

[[nodiscard]] std::string replyLine(const Registry& registry, std::string_view line, FakeTarget& target) {
    const std::vector<Reply> replies = registry.run(line, target);
    REQUIRE(replies.size() == 1);
    return replies[0].line();
}

} // namespace

TEST_CASE("UTA-0067 INV-1: one line - one reply", "[client][console]") {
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
    for (const std::string_view name : {"goto", "walk", "fly", "dummy", "hold", "turn", "starts", "spawn", "status"}) CHECK(player.find(name) == nullptr);
    CHECK(replyLine(player, "goto 1 2 3 4 5", target) == "error goto: no such command");
    CHECK(target.calls.empty());
#if UTA_DEV_CONSOLE
    // The same names are there in a build that has them, so the absence above
    // is the build's and not a misspelling.
    const Registry built = uta::client::buildCommands();
    for (const std::string_view name : {"goto", "walk", "fly", "dummy", "hold", "turn", "starts", "spawn", "status"}) {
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

TEST_CASE("UTA-0552: a streamed line is kept to one byte past the cap", "[client][console]") {
    using uta::client::MAX_COMMAND_LINE;
    // A line far past the cap, between a blank line and a last line with no end.
    std::istringstream in("fps on\n\nfps " + std::string(100000, 'x') + "\nfps off");
    const auto feed = uta::client::streamFeed(in);
    std::vector<std::string> lines;
    for (int tries = 0; !feed->finished() && tries < 10000; ++tries) {
        if (auto line = feed->next())
            lines.push_back(std::move(*line));
        else
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    REQUIRE(lines.size() == 4);
    CHECK(lines[0] == "fps on");
    CHECK(lines[1].empty());
    CHECK(lines[2].size() == MAX_COMMAND_LINE + 1);
    CHECK(lines[3] == "fps off");
    // Cut one byte past the cap, the line is still refused as too long.
    const Registry registry = uta::client::buildCommands();
    FakeTarget target;
    CHECK(replyLine(registry, lines[2], target) == "error fps: the line is too long");
    CHECK(target.calls.empty());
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

TEST_CASE("UTA-0716: two Enters in one frame hand over both lines in order", "[client][console]") {
    using uta::uinput::Key;
    Console console;
    console.key(Key::Grave);
    console.text("where");
    console.key(Key::Return);
    console.text("help");
    console.key(Key::Return);
    CHECK(console.takeLine() == "where");
    CHECK(console.takeLine() == "help");
    CHECK_FALSE(console.takeLine().has_value());
}

TEST_CASE("UTA-0716: goto refuses a coordinate no float holds", "[client][console]") {
    const std::vector<std::string_view> far{"0", "-1e300", "0", "0", "0"};
    const std::vector<std::string_view> near{"0", "-1e30", "0", "0", "0"};
    CHECK_FALSE(uta::client::parsePose(far).has_value());
    CHECK(uta::client::parsePose(near).has_value());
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

TEST_CASE("UTA-0065 INV-1: a hold lasts its frames", "[client][console]") {
    using uta::uinput::Action;
    uta::client::Holds holds;
    holds.hold(Action::Forward, 3);
    for (int frame = 0; frame < 3; ++frame) {
        uta::uinput::Frame input;
        holds.apply(input);
        CHECK(input.forward == 1);
    }
    uta::uinput::Frame after;
    holds.apply(after);
    CHECK(after.forward == 0);

    // A hold of 0 lets go at once, and a held action is set over the keys'.
    holds.hold(Action::Back, 5);
    holds.hold(Action::Fire, 5);
    uta::uinput::Frame keys;
    keys.forward = 1;
    holds.apply(keys);
    CHECK(keys.forward == -1);
    CHECK(keys.fire);
    holds.hold(Action::Back, 0);
    uta::uinput::Frame released;
    holds.apply(released);
    CHECK(released.forward == 0);
    CHECK(released.fire);

    CHECK(uta::client::Holds::actionNamed("AltFire") == Action::AltFire);
    CHECK_FALSE(uta::client::Holds::actionNamed("jump").has_value());
}

TEST_CASE("UTA-0065 INV-3: a turn is spent once", "[client][console]") {
    uta::client::Holds holds;
    holds.turn(1000, -200);
    uta::uinput::Frame first;
    first.lookRight = 5;
    holds.apply(first);
    CHECK(first.lookRight == 1005);
    CHECK(first.lookUp == -200);
    uta::uinput::Frame second;
    holds.apply(second);
    CHECK(second.lookRight == 0);
    CHECK(second.lookUp == 0);
}

#if UTA_DEV_CONSOLE
TEST_CASE("UTA-0065 SS 4.2: the harness's commands and their replies", "[client][console]") {
    const Registry registry = uta::client::buildCommands();
    FakeTarget target;
    CHECK(replyLine(registry, "hold forward 120", target) == "ok hold: forward 120");
    CHECK(replyLine(registry, "turn 16384 -100", target) == "ok turn: 16384 -100");
    CHECK(replyLine(registry, "starts", target) ==
          "ok starts: 2 of 3; 1.00 2.00 3.00 16384; -4.50 0.00 7.25 0");
    CHECK(replyLine(registry, "spawn 1", target) == "ok spawn: 1");
    CHECK(replyLine(registry, "status", target) == "ok status: walking speed 400 health 100 deaths 1 ms 9.8");
    CHECK(target.calls ==
          std::vector<std::string>{"hold 120", "turn", "starts", "spawn 1", "status"});

    // Wrong arguments reach nothing; a refused spawn carries its reason.
    target.calls.clear();
    for (const std::string_view line : {"hold jump 3", "hold forward", "hold forward -1", "turn 1", "turn a b",
                                        "starts 1", "spawn", "spawn -1", "status now"})
        CHECK(replyLine(registry, line, target).starts_with("error "));
    CHECK(target.calls.empty());
    CHECK(replyLine(registry, "spawn 2", target) == "error spawn: no spawn 2; there are 2");
}
#endif
