// UTA-0067: the console -- docs/specs/UTA-0067-developer-console.md. One
// registry runs every command, typed on the grave key, read from a command
// file or from standard input, and each writes one reply line.
//
// No SDL and no renderer: commands act through ConsoleTarget, which the
// viewer implements and the unit tests fake. The player commands live in
// Console.cpp, which every build compiles; the dev commands in
// DevCommands.cpp, which only a UTA_DEV_CONSOLE build compiles (SS 4.1).

#pragma once

#include "uinput/Input.h"

#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <filesystem>
#include <functional>
#include <istream>
#include <memory>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

namespace uta::client {

/// SS 6: a longer line is refused, from any source.
inline constexpr std::size_t MAX_COMMAND_LINE = 4096;

/// SS 4.4: whether a command changes only what this client shows, or the game.
/// Until unet routes World commands to a server, both run here.
enum class CommandClass : std::uint8_t { Local, World };

/// SS 4.4: which build carries a command.
enum class CommandBuild : std::uint8_t { Player, Dev };

/// A pose as `poseLine` writes it (FlyCamera.h): x y z, then pitch, yaw and
/// roll in UT angle units, then the field of view across the screen.
struct Pose {
    std::array<double, 3> location{};
    std::int32_t pitch = 0, yaw = 0, roll = 0;
    std::optional<double> fov;
};

/// `words` as `goto`'s arguments: five, or seven with roll and the field of
/// view. Nothing where a word is not a number or the count is wrong.
[[nodiscard]] std::optional<Pose> parsePose(std::span<const std::string_view> words);

/// A whole word as a `Number`; nothing where it is not one, or is not finite.
template <typename Number>
[[nodiscard]] std::optional<Number> numberOf(std::string_view word) {
    Number value{};
    const auto [end, error] = std::from_chars(word.data(), word.data() + word.size(), value);
    if (error != std::errc{} || end != word.data() + word.size()) return std::nullopt;
    if constexpr (std::is_floating_point_v<Number>)
        if (!std::isfinite(value)) return std::nullopt;
    return value;
}

/// UTA-0065's `starts`: the map's PlayerStart count, and the walker's spawns
/// (those standable of them) as x, y, z and yaw.
struct StartList {
    std::size_t placed = 0;
    std::vector<std::array<double, 4>> spawns;
};

/// UTA-0065's `status`: the body and the last frame.
struct BodyStatus {
    bool flying = false;
    std::string physics; ///< walking, falling, mantling or swimming
    double speed = 0;    ///< horizontal, UT units a second
    double health = 0;
    std::uint32_t deaths = 0;
    double frameMilliseconds = 0;
};

/// The actions `hold` takes, by the names it takes them by. Holds::apply
/// sets them in this order, so where two set one field the later wins: back
/// over forward, right over left, down over up.
inline constexpr auto HELD_ACTIONS = std::to_array<std::pair<std::string_view, uinput::Action>>({
    {"forward", uinput::Action::Forward},
    {"back", uinput::Action::Back},
    {"left", uinput::Action::Left},
    {"right", uinput::Action::Right},
    {"up", uinput::Action::Up},
    {"down", uinput::Action::Down},
    {"walk", uinput::Action::Walk},
    {"fire", uinput::Action::Fire},
    {"altfire", uinput::Action::AltFire},
});

/// UTA-0065 SS 4.3: actions a script holds down, as if their keys were, and
/// a turn waiting for the next frame. The viewer applies it to every drawn
/// frame's input.
class Holds {
public:
    /// The action HELD_ACTIONS gives `name`, matched in any case. Nothing
    /// for another name.
    [[nodiscard]] static std::optional<uinput::Action> actionNamed(std::string_view name);

    /// Holds `action` for the next `frames` applies; 0 releases it. A second
    /// hold of one action replaces the first's count.
    void hold(uinput::Action action, std::uint32_t frames);
    /// Adds a turn, in UT angle units, to the next apply.
    void turn(double yaw, double pitch);
    /// Sets each held action's field on `frame` to its full value, over the
    /// keys' (in HELD_ACTIONS's order, where two set one field), adds the
    /// waiting turn, then counts every hold down by one.
    void apply(uinput::Frame& frame);

private:
    /// Frames each held action has left, in HELD_ACTIONS's order.
    std::array<std::uint32_t, HELD_ACTIONS.size()> left_{};
    double yaw_ = 0, pitch_ = 0;
};

/// What a command acts on: the viewer, or a test's fake. A failure returns
/// its reason, which the reply carries.
class ConsoleTarget {
public:
    virtual ~ConsoleTarget() = default;

    /// The view's pose line as it stands, then " zone <n>" or " zone none".
    [[nodiscard]] virtual std::expected<std::string, std::string> where() = 0;
    /// The field of view now, after FlyCamera's clamp.
    virtual double setFov(double degrees) = 0;
    virtual void showFrameRate(bool on) = 0;
    virtual void setFlashlight(bool on) = 0;
    /// The capture folder written.
    [[nodiscard]] virtual std::expected<std::filesystem::path, std::string> capture() = 0;
    virtual void quit() = 0;

    // The dev commands' (DevCommands.cpp).
    [[nodiscard]] virtual std::expected<void, std::string> goTo(const Pose& pose) = 0;
    /// True walks, false flies. Already so is not a failure.
    [[nodiscard]] virtual std::expected<void, std::string> setWalking(bool walking) = 0;
    [[nodiscard]] virtual std::expected<void, std::string> dropDummy() = 0;
    // UTA-0065's (docs/specs/UTA-0065-unattended-map-runs.md SS 4.2).
    virtual void hold(uinput::Action action, std::uint32_t frames) = 0;
    virtual void turn(double yaw, double pitch) = 0;
    [[nodiscard]] virtual std::expected<StartList, std::string> starts() = 0;
    [[nodiscard]] virtual std::expected<void, std::string> spawn(std::size_t index) = 0;
    [[nodiscard]] virtual BodyStatus status() = 0;
};

/// What one command did: ok or not, its detail or reason, and for `wait` the
/// frames its source holds for.
struct Outcome {
    bool ok = true;
    std::string text;
    std::uint32_t waitFrames = 0;
};

/// One reply line, SS 4.2: "ok <name>: <detail>" or "error <name>: <reason>".
struct Reply {
    bool ok = true;
    std::string name; ///< lower-cased
    std::string text;
    std::uint32_t waitFrames = 0;

    /// Sanitised, so never more than one line.
    [[nodiscard]] std::string line() const;
};

using CommandArgs = std::span<const std::string_view>;

struct Command {
    std::string name; ///< lower case
    std::string usage; ///< the arguments, as `help` lists them
    CommandClass kind = CommandClass::Local;
    CommandBuild build = CommandBuild::Player;
    std::function<Outcome(ConsoleTarget&, CommandArgs)> run;
};

/// `command` running `run`, where nothing back means the arguments were
/// wrong: the reply is then "usage: <name> <usage>", and ", <note>" where
/// there is one, built from the command's own fields so it says what `help`
/// lists.
[[nodiscard]] Command withUsage(Command command, std::string_view note,
                                std::function<std::optional<Outcome>(ConsoleTarget&, CommandArgs)> run);

class Registry {
public:
    /// False, adding nothing, where a command of that name is already here.
    bool add(Command command);
    [[nodiscard]] const Command* find(std::string_view name) const noexcept;
    [[nodiscard]] const std::vector<Command>& commands() const noexcept { return commands_; }

    /// One line, SS 4.2. Nothing for a blank or comment line; otherwise
    /// exactly one reply. `help` replies once per command, so it returns
    /// them all; every other line returns one.
    [[nodiscard]] std::vector<Reply> run(std::string_view line, ConsoleTarget& target) const;

private:
    std::vector<Command> commands_;
};

/// The player commands alone: every build's.
[[nodiscard]] Registry playerCommands();
/// Adds the dev commands. A build without UTA_DEV_CONSOLE adds none.
void addDevCommands(Registry& registry);
/// This build's registry: the player commands, and the dev ones where built.
[[nodiscard]] Registry buildCommands();

/// Where a source's lines come from. `next` returns a line that is ready, or
/// nothing; `finished` says no line will ever come again.
class LineFeed {
public:
    virtual ~LineFeed() = default;
    [[nodiscard]] virtual std::optional<std::string> next() = 0;
    [[nodiscard]] virtual bool finished() const = 0;
};

/// A command file's lines, all ready at once. Nothing, with the reason, where
/// the file cannot be read.
[[nodiscard]] std::expected<std::unique_ptr<LineFeed>, std::string> fileFeed(const std::filesystem::path& file);
/// The given lines: the tests' feed.
[[nodiscard]] std::unique_ptr<LineFeed> linesFeed(std::vector<std::string> lines);
/// `in`'s lines, read on a thread of its own so a slow writer never stalls a
/// frame. The thread is detached: one blocked reading an open stream cannot
/// be stopped, and must not hold up the program's exit.
[[nodiscard]] std::unique_ptr<LineFeed> streamFeed(std::istream& in);

/// SS 4.3: a script from one feed, run a frame at a time.
class Script {
public:
    explicit Script(std::unique_ptr<LineFeed> feed) : feed_(std::move(feed)) {}

    /// The start of a frame: runs ready lines until a `wait`, writing each
    /// reply to `out`. A `wait <n>` set here holds the next line until the
    /// start of the frame n frames on.
    void frame(const Registry& registry, ConsoleTarget& target, std::ostream& out);
    /// Whether any command replied error (SS 4.3's exit code).
    [[nodiscard]] bool failed() const noexcept { return failed_; }

private:
    std::unique_ptr<LineFeed> feed_;
    std::uint32_t waiting_ = 0;
    bool failed_ = false;
};

/// SS 4.5: the typed console. It edits the line and keeps the scrollback; the
/// viewer runs the lines it hands over.
class Console {
public:
    /// Replies kept for the overlay.
    static constexpr std::size_t SCROLLBACK = 8;

    [[nodiscard]] bool isOpen() const noexcept { return open_; }
    /// A key press. True where the console took it, so it goes no further:
    /// every key while open, and grave while closed, which opens it.
    /// Escape and grave close an open console; Enter hands its line over;
    /// Backspace deletes a character.
    bool key(uinput::Key key);
    /// Typed text while open. Only printable ASCII is kept, and not grave
    /// or tilde, which the key that opens the console also types.
    void text(std::string_view typed);
    /// The oldest line Enter handed over that is not yet taken, once.
    [[nodiscard]] std::optional<std::string> takeLine();
    void addReply(std::string line);
    /// The scrollback, then the line being typed after a ':' prompt.
    [[nodiscard]] std::string overlayText() const;

private:
    bool open_ = false;
    std::string line_;
    std::deque<std::string> entered_; ///< more than one where a slow frame saw two Enters
    std::deque<std::string> scrollback_;
};

} // namespace uta::client
