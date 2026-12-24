// UTA-0067: the console's parser, registry, sources and typed line, and the
// player commands. docs/specs/UTA-0067-developer-console.md.

#include "Console.h"
#include "core/Ascii.h"
#include "core/FileSystem.h"
#include "core/Log.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <fstream>
#include <limits>
#include <mutex>
#include <thread>
#include <type_traits>
#include <utility>

namespace uta::client {

namespace {

/// The line's words, split on spaces and tabs.
[[nodiscard]] std::vector<std::string_view> wordsOf(std::string_view line) {
    std::vector<std::string_view> words;
    std::size_t at = 0;
    while (at < line.size()) {
        const std::size_t start = line.find_first_not_of(" \t", at);
        if (start == std::string_view::npos) break;
        const std::size_t end = std::min(line.find_first_of(" \t", start), line.size());
        words.push_back(line.substr(start, end - start));
        at = end;
    }
    return words;
}

[[nodiscard]] Outcome failure(std::string reason) { return {.ok = false, .text = std::move(reason)}; }

/// "on" or "off"; nothing otherwise.
[[nodiscard]] std::optional<bool> switchOf(CommandArgs args) {
    if (args.size() != 1) return std::nullopt;
    const std::string word = asciiFolded(args[0]);
    if (word == "on") return true;
    if (word == "off") return false;
    return std::nullopt;
}

} // namespace

std::optional<uinput::Action> Holds::actionNamed(std::string_view name) {
    const std::string word = asciiFolded(name);
    for (const auto& [held, action] : HELD_ACTIONS)
        if (word == held) return action;
    return std::nullopt;
}

void Holds::hold(uinput::Action action, std::uint32_t frames) {
    for (std::size_t i = 0; i < HELD_ACTIONS.size(); ++i)
        if (HELD_ACTIONS[i].second == action) left_[i] = frames;
}

void Holds::turn(double yaw, double pitch) {
    yaw_ += yaw;
    pitch_ += pitch;
}

void Holds::apply(uinput::Frame& frame) {
    for (std::size_t i = 0; i < HELD_ACTIONS.size(); ++i) {
        if (left_[i] == 0) continue;
        --left_[i];
        switch (HELD_ACTIONS[i].second) {
        case uinput::Action::Forward: frame.forward = 1; break;
        case uinput::Action::Back: frame.forward = -1; break;
        case uinput::Action::Left: frame.right = -1; break;
        case uinput::Action::Right: frame.right = 1; break;
        case uinput::Action::Up: frame.up = 1; break;
        case uinput::Action::Down: frame.up = -1; break;
        case uinput::Action::Walk: frame.walk = true; break;
        case uinput::Action::Fire: frame.fire = true; break;
        case uinput::Action::AltFire: frame.altFire = true; break;
        default: break; // HELD_ACTIONS names no other
        }
    }
    frame.lookRight += yaw_;
    frame.lookUp += pitch_;
    yaw_ = pitch_ = 0;
}

std::optional<Pose> parsePose(std::span<const std::string_view> words) {
    if (words.size() != 5 && words.size() != 7) return std::nullopt;
    Pose pose;
    for (std::size_t i = 0; i < 3; ++i) {
        const auto value = numberOf<double>(words[i]);
        // A camera holds floats, and converting past their range is undefined.
        if (!value || std::abs(*value) > std::numeric_limits<float>::max()) return std::nullopt;
        pose.location[i] = *value;
    }
    const auto pitch = numberOf<std::int32_t>(words[3]);
    const auto yaw = numberOf<std::int32_t>(words[4]);
    if (!pitch || !yaw) return std::nullopt;
    pose.pitch = *pitch;
    pose.yaw = *yaw;
    if (words.size() == 7) {
        const auto roll = numberOf<std::int32_t>(words[5]);
        const auto fov = numberOf<double>(words[6]);
        if (!roll || !fov) return std::nullopt;
        pose.roll = *roll;
        pose.fov = *fov;
    }
    return pose;
}

std::string Reply::line() const {
    return sanitised(std::format("{} {}: {}", ok ? "ok" : "error", name, text));
}

Command withUsage(Command command, std::string_view note,
                  std::function<std::optional<Outcome>(ConsoleTarget&, CommandArgs)> run) {
    std::string misuse = std::format("usage: {} {}", command.name, command.usage);
    if (!note.empty()) misuse += std::format(", {}", note);
    command.run = [misuse = std::move(misuse), run = std::move(run)](ConsoleTarget& target, CommandArgs args) {
        std::optional<Outcome> outcome = run(target, args);
        return outcome ? std::move(*outcome) : failure(misuse);
    };
    return command;
}

bool Registry::add(Command command) {
    if (find(command.name) != nullptr) return false;
    commands_.push_back(std::move(command));
    return true;
}

const Command* Registry::find(std::string_view name) const noexcept {
    for (const Command& command : commands_)
        if (command.name == name) return &command;
    return nullptr;
}

std::vector<Reply> Registry::run(std::string_view line, ConsoleTarget& target) const {
    const std::vector<std::string_view> words = wordsOf(line);
    if (words.empty() || words.front().front() == '#') return {};
    const std::string name = asciiFolded(words.front());
    if (line.size() > MAX_COMMAND_LINE) return {{.ok = false, .name = name, .text = "the line is too long"}};
    const Command* const command = find(name);
    if (command == nullptr) return {{.ok = false, .name = name, .text = "no such command"}};
    if (name == "help") {
        if (words.size() != 1) return {{.ok = false, .name = name, .text = "takes no arguments"}};
        std::vector<Reply> replies;
        for (const Command& each : commands_) {
            std::string text = each.name;
            if (!each.usage.empty()) text += ' ' + each.usage;
            text += each.kind == CommandClass::World ? " (world)" : " (local)";
            replies.push_back({.name = name, .text = std::move(text)});
        }
        return replies;
    }
    const Outcome outcome = command->run(target, CommandArgs(words).subspan(1));
    return {{.ok = outcome.ok, .name = name, .text = outcome.text, .waitFrames = outcome.waitFrames}};
}

Registry playerCommands() {
    Registry registry;
    // help is answered by Registry::run, which lists the registry it is in.
    registry.add({.name = "help", .run = [](ConsoleTarget&, CommandArgs) { return Outcome{}; }});
    registry.add({.name = "where", .run = [](ConsoleTarget& target, CommandArgs args) {
                      if (!args.empty()) return failure("takes no arguments");
                      auto at = target.where();
                      return at ? Outcome{.text = std::move(*at)} : failure(std::move(at.error()));
                  }});
    registry.add(withUsage({.name = "fov", .usage = "<degrees>"}, {},
                           [](ConsoleTarget& target, CommandArgs args) -> std::optional<Outcome> {
                               const auto degrees = args.size() == 1 ? numberOf<double>(args[0]) : std::nullopt;
                               if (!degrees) return std::nullopt;
                               return Outcome{.text = std::format("{:.2f}", target.setFov(*degrees))};
                           }));
    registry.add(withUsage({.name = "fps", .usage = "on|off"}, {},
                           [](ConsoleTarget& target, CommandArgs args) -> std::optional<Outcome> {
                               const auto on = switchOf(args);
                               if (!on) return std::nullopt;
                               target.showFrameRate(*on);
                               return Outcome{.text = *on ? "on" : "off"};
                           }));
    registry.add(withUsage({.name = "flashlight", .usage = "on|off"}, {},
                           [](ConsoleTarget& target, CommandArgs args) -> std::optional<Outcome> {
                               const auto on = switchOf(args);
                               if (!on) return std::nullopt;
                               target.setFlashlight(*on);
                               return Outcome{.text = *on ? "on" : "off"};
                           }));
    registry.add({.name = "capture", .run = [](ConsoleTarget& target, CommandArgs args) {
                      if (!args.empty()) return failure("takes no arguments");
                      auto folder = target.capture();
                      return folder ? Outcome{.text = folder->string()} : failure(std::move(folder.error()));
                  }});
    registry.add(withUsage({.name = "wait", .usage = "<frames>"}, "a whole number above zero",
                           [](ConsoleTarget&, CommandArgs args) -> std::optional<Outcome> {
                               const auto frames = args.size() == 1 ? numberOf<std::uint32_t>(args[0]) : std::nullopt;
                               if (!frames || *frames == 0) return std::nullopt;
                               return Outcome{.text = std::format("{} frames", *frames), .waitFrames = *frames};
                           }));
    registry.add({.name = "quit", .run = [](ConsoleTarget& target, CommandArgs args) {
                      if (!args.empty()) return failure("takes no arguments");
                      target.quit();
                      return Outcome{.text = "after this frame"};
                  }});
    return registry;
}

#if !UTA_DEV_CONSOLE
// SS 4.1: a build without the dev commands compiles none of them.
void addDevCommands(Registry&) {}
#endif

Registry buildCommands() {
    Registry registry = playerCommands();
    addDevCommands(registry);
    return registry;
}

namespace {

class Lines final : public LineFeed {
public:
    explicit Lines(std::vector<std::string> lines) : lines_(std::move(lines)) {}
    std::optional<std::string> next() override {
        if (at_ >= lines_.size()) return std::nullopt;
        return std::move(lines_[at_++]);
    }
    bool finished() const override { return at_ >= lines_.size(); }

private:
    std::vector<std::string> lines_;
    std::size_t at_ = 0;
};

/// One line of `in` without its end, as std::getline reads one, but kept to
/// `cap` bytes: the rest of a longer line is read and dropped, so a line that
/// never ends cannot fill memory. False at the end with nothing read.
bool readLine(std::istream& in, std::string& line, std::size_t cap) {
    line.clear();
    for (int c = in.get(); c != std::istream::traits_type::eof(); c = in.get()) {
        if (c == '\n') return true;
        if (line.size() < cap) line.push_back(static_cast<char>(c));
    }
    return !line.empty(); // a last line with no end; cap is never 0
}

/// What the reading thread and the frame share. The thread holds it too, so
/// a feed dropped while the thread blocks leaves it nothing dangling.
struct StreamState {
    std::mutex lock;
    std::deque<std::string> ready;
    bool ended = false;
};

class StreamLines final : public LineFeed {
public:
    explicit StreamLines(std::istream& in) : state_(std::make_shared<StreamState>()) {
        std::thread([state = state_, &in] {
            // One byte past the cap, so Registry::run still refuses it as too long.
            for (std::string line; readLine(in, line, MAX_COMMAND_LINE + 1);) {
                const std::scoped_lock hold(state->lock);
                state->ready.push_back(std::move(line));
            }
            const std::scoped_lock hold(state->lock);
            state->ended = true;
        }).detach();
    }
    std::optional<std::string> next() override {
        const std::scoped_lock hold(state_->lock);
        if (state_->ready.empty()) return std::nullopt;
        std::string line = std::move(state_->ready.front());
        state_->ready.pop_front();
        return line;
    }
    bool finished() const override {
        const std::scoped_lock hold(state_->lock);
        return state_->ended && state_->ready.empty();
    }

private:
    std::shared_ptr<StreamState> state_;
};

} // namespace

std::expected<std::unique_ptr<LineFeed>, std::string> fileFeed(const std::filesystem::path& file) {
    std::ifstream in(file);
    if (!in) return std::unexpected(std::format("{} cannot be read", fs::utf8(file)));
    std::vector<std::string> lines;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back(); // a file written on Windows
        lines.push_back(std::move(line));
    }
    if (in.bad()) return std::unexpected(std::format("{} did not read to its end", fs::utf8(file)));
    return std::make_unique<Lines>(std::move(lines));
}

std::unique_ptr<LineFeed> linesFeed(std::vector<std::string> lines) {
    return std::make_unique<Lines>(std::move(lines));
}

std::unique_ptr<LineFeed> streamFeed(std::istream& in) { return std::make_unique<StreamLines>(in); }

void Script::frame(const Registry& registry, ConsoleTarget& target, std::ostream& out) {
    if (waiting_ > 0 && --waiting_ > 0) return;
    while (auto line = feed_->next()) {
        // A line from Windows. fileFeed strips its own; this covers
        // streamFeed's and linesFeed's, which do not.
        if (!line->empty() && line->back() == '\r') line->pop_back();
        std::uint32_t wait = 0;
        for (const Reply& reply : registry.run(*line, target)) {
            out << reply.line() << '\n';
            if (!reply.ok) failed_ = true;
            wait = std::max(wait, reply.waitFrames);
        }
        out.flush();
        if (wait > 0) {
            waiting_ = wait;
            return;
        }
    }
}

bool Console::key(uinput::Key key) {
    using uinput::Key;
    if (!open_) {
        if (key != Key::Grave) return false;
        open_ = true;
        line_.clear();
        return true;
    }
    if (key == Key::Grave || key == Key::Escape) {
        open_ = false;
        line_.clear();
    } else if (key == Key::Return) {
        entered_.push_back(std::exchange(line_, {}));
    } else if (key == Key::Backspace && !line_.empty()) {
        line_.pop_back();
    }
    return true;
}

void Console::text(std::string_view typed) {
    if (!open_) return;
    for (const char c : typed) {
        if (c < ' ' || c > '~' || c == '`' || c == '~') continue;
        if (line_.size() >= MAX_COMMAND_LINE) return;
        line_ += c;
    }
}

std::optional<std::string> Console::takeLine() {
    if (entered_.empty()) return std::nullopt;
    std::string line = std::move(entered_.front());
    entered_.pop_front();
    return line;
}

void Console::addReply(std::string line) {
    scrollback_.push_back(std::move(line));
    while (scrollback_.size() > SCROLLBACK) scrollback_.pop_front();
}

std::string Console::overlayText() const {
    std::string text;
    for (const std::string& reply : scrollback_) text += reply + '\n';
    return text + ": " + line_;
}

} // namespace uta::client
