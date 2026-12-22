// What ut-ants draws of a game -- docs/specs/UTA-0019-weapon-set.md SS 4.8.
// Projectiles are spheres, an instant hit or a beam a short-lived line, a
// dummy a cylinder coloured by its health; an explosion is UTA-0470's blast;
// and the overlay's lines name the weapon, its ammo and the player's health.
// Weapon models are UTA-0489.
//
// No SDL and no device here, so the unit tests can drive it.

#pragma once

#include "Walker.h"

#include "ugame/Game.h"
#include "urender/Blasts.h"
#include "urender/Shapes.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace uta::client {

class StandIns {
public:
    /// Seconds a shot's line stays on screen; an explosion stays urender::BLAST_SECONDS.
    static constexpr double LINE_SECONDS = 0.12;

    /// Ages what is showing by `seconds`, drops what has run out, and adds
    /// `events`, each drawn at least once.
    void advance(double seconds, std::span<const ugame::Event> events);

    /// The frame's shapes: every living body of `game` but the first, which is
    /// the player's own; every shot, by its kind in `set`, but the shell the
    /// player steers, which is where the view is; each Redeemer wave whose kind
    /// `set` has; and the lines `advance` holds.
    [[nodiscard]] std::vector<urender::Shape> shapes(const ugame::Game& game, const ugame::WeaponSet& set) const;

    /// UTA-0470: the frame's explosions, each at its age. A strike with no
    /// blast radius, such as a flak chunk's, is none.
    [[nodiscard]] std::vector<urender::Blast> blasts() const;

private:
    struct Effect {
        ugame::Event event;
        double age = 0;
        std::uint32_t seed = 0; ///< an explosion's, so no two look alike
    };
    std::vector<Effect> effects_;
    std::uint32_t seeds_ = 0;
};

/// The overlay's lines for `body`: its weapon's name, that weapon's ammo
/// where it holds any, its health, and what `lastHit` did to a dummy.
[[nodiscard]] std::string hudText(const ugame::Body& body, const ugame::WeaponSet& set,
                                  const std::optional<Walker::Hit>& lastHit);

} // namespace uta::client
