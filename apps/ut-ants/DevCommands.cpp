// UTA-0067: the dev commands -- docs/specs/UTA-0067-developer-console.md
// SS 4.4. Compiled only where UTA_DEV_CONSOLE is on, so a build without it
// does not carry them (SS 4.1). Every one here is a World command: until unet
// sends those to a server, this viewer is its own.

#include "Console.h"

#include <utility>

namespace uta::client {

namespace {

[[nodiscard]] Outcome done(std::expected<void, std::string> result, std::string text) {
    if (!result) return {.ok = false, .text = std::move(result.error())};
    return {.text = std::move(text)};
}

} // namespace

void addDevCommands(Registry& registry) {
    registry.add({.name = "goto",
                  .usage = "<x> <y> <z> <pitch> <yaw> [<roll> <fov>]",
                  .kind = CommandClass::World,
                  .build = CommandBuild::Dev,
                  .run = [](ConsoleTarget& target, CommandArgs args) {
                      const std::optional<Pose> pose = parsePose(args);
                      if (!pose)
                          return Outcome{.ok = false, .text = "usage: goto <x> <y> <z> <pitch> <yaw> [<roll> <fov>]"};
                      return done(target.goTo(*pose), "there");
                  }});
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
}

} // namespace uta::client
