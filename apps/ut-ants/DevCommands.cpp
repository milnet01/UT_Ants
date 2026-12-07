// UTA-0067: the dev commands -- docs/specs/UTA-0067-developer-console.md
// SS 4.4. Compiled only where UTA_DEV_CONSOLE is on, so a build without it
// does not carry them (SS 4.1). Every one here is a World command: until unet
// sends those to a server, this viewer is its own. UTA-0065's harness adds
// hold, turn, starts, spawn and status
// (docs/specs/UTA-0065-unattended-map-runs.md SS 4.2).

#include "Console.h"

#include <format>
#include <utility>

namespace uta::client {

namespace {

[[nodiscard]] Outcome done(std::expected<void, std::string> result, std::string text) {
    if (!result) return {.ok = false, .text = std::move(result.error())};
    return {.text = std::move(text)};
}

/// HELD_ACTIONS's names, between bars.
[[nodiscard]] std::string heldNames() {
    std::string names;
    for (const auto& [name, action] : HELD_ACTIONS) {
        if (!names.empty()) names += '|';
        names += name;
    }
    return names;
}

} // namespace

void addDevCommands(Registry& registry) {
    registry.add(withUsage({.name = "goto",
                            .usage = "<x> <y> <z> <pitch> <yaw> [<roll> <fov>]",
                            .kind = CommandClass::World,
                            .build = CommandBuild::Dev},
                           {}, [](ConsoleTarget& target, CommandArgs args) -> std::optional<Outcome> {
                               const std::optional<Pose> pose = parsePose(args);
                               if (!pose) return std::nullopt;
                               return done(target.goTo(*pose), "there");
                           }));
    for (const bool walking : {true, false})
        registry.add({.name = walking ? "walk" : "fly",
                      .kind = CommandClass::World,
                      .build = CommandBuild::Dev,
                      .run = [walking](ConsoleTarget& target, CommandArgs args) {
                          if (!args.empty()) return Outcome{.ok = false, .text = "takes no arguments"};
                          return done(target.setWalking(walking), walking ? "walking" : "flying");
                      }});
    registry.add({.name = "dummy",
                  .kind = CommandClass::World,
                  .build = CommandBuild::Dev,
                  .run = [](ConsoleTarget& target, CommandArgs args) {
                      if (!args.empty()) return Outcome{.ok = false, .text = "takes no arguments"};
                      return done(target.dropDummy(), "a dummy stands ahead");
                  }});
    registry.add(withUsage({.name = "hold",
                            .usage = std::format("<{}> <frames>", heldNames()),
                            .kind = CommandClass::World,
                            .build = CommandBuild::Dev},
                           "0 to let go", [](ConsoleTarget& target, CommandArgs args) -> std::optional<Outcome> {
                               const auto action = args.size() == 2 ? Holds::actionNamed(args[0]) : std::nullopt;
                               const auto frames = args.size() == 2 ? numberOf<std::uint32_t>(args[1]) : std::nullopt;
                               if (!action || !frames) return std::nullopt;
                               target.hold(*action, *frames);
                               return Outcome{.text = std::format("{} {}", args[0], *frames)};
                           }));
    registry.add(withUsage({.name = "turn",
                            .usage = "<yaw> <pitch>",
                            .kind = CommandClass::World,
                            .build = CommandBuild::Dev},
                           "in UT angle units", [](ConsoleTarget& target, CommandArgs args) -> std::optional<Outcome> {
                               const auto yaw = args.size() == 2 ? numberOf<double>(args[0]) : std::nullopt;
                               const auto pitch = args.size() == 2 ? numberOf<double>(args[1]) : std::nullopt;
                               if (!yaw || !pitch) return std::nullopt;
                               target.turn(*yaw, *pitch);
                               return Outcome{.text = std::format("{} {}", args[0], args[1])};
                           }));
    registry.add({.name = "starts",
                  .kind = CommandClass::World,
                  .build = CommandBuild::Dev,
                  .run = [](ConsoleTarget& target, CommandArgs args) {
                      if (!args.empty()) return Outcome{.ok = false, .text = "takes no arguments"};
                      const auto list = target.starts();
                      if (!list) return Outcome{.ok = false, .text = list.error()};
                      std::string text = std::format("{} of {}", list->spawns.size(), list->placed);
                      for (const auto& [x, y, z, yaw] : list->spawns)
                          text += std::format("; {:.2f} {:.2f} {:.2f} {:.0f}", x, y, z, yaw);
                      return Outcome{.text = std::move(text)};
                  }});
    registry.add(withUsage({.name = "spawn",
                            .usage = "<index>",
                            .kind = CommandClass::World,
                            .build = CommandBuild::Dev},
                           "from starts' list", [](ConsoleTarget& target, CommandArgs args) -> std::optional<Outcome> {
                               const auto index = args.size() == 1 ? numberOf<std::size_t>(args[0]) : std::nullopt;
                               if (!index) return std::nullopt;
                               return done(target.spawn(*index), std::string(args[0]));
                           }));
    registry.add({.name = "status",
                  .kind = CommandClass::World,
                  .build = CommandBuild::Dev,
                  .run = [](ConsoleTarget& target, CommandArgs args) {
                      if (!args.empty()) return Outcome{.ok = false, .text = "takes no arguments"};
                      const BodyStatus status = target.status();
                      if (status.flying) return Outcome{.text = std::format("flying ms {:.1f}", status.frameMilliseconds)};
                      return Outcome{.text = std::format("{} speed {:.0f} health {:.0f} deaths {} ms {:.1f}",
                                                         status.physics, status.speed, status.health, status.deaths,
                                                         status.frameMilliseconds)};
                  }});
}

} // namespace uta::client
