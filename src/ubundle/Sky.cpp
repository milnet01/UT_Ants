// Where the level's sky is seen from -- Sky.h.

#include "ubundle/Sky.h"

#include "core/Ascii.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace uta::ubundle {
namespace {

bool isSkyZone(const ActorClass& actorClass) { return isOrDescendsFrom(actorClass, "engine.skyzoneinfo"); }

} // namespace

std::optional<SkyView> skyViewOf(const Placements& placements) {
    std::optional<SkyView> any, highDetail;
    std::vector<const ActorPlacement*> skies;
    for (const ActorPlacement& actor : placements.actors)
        if (actor.classIndex < placements.classes.size() && isSkyZone(placements.classes[actor.classIndex]))
            skies.push_back(&actor);
    // UTA-0700: PLAC is sorted by export, and the engine walks the level's own
    // list. Stable, so placements with no slots keep the order they are in.
    std::ranges::stable_sort(skies, {}, &ActorPlacement::slot);
    for (const ActorPlacement* const sky : skies) {
        const ActorPlacement& actor = *sky;
        SkyView view;
        bool high = false;
        // The class's effective defaults, then the actor's own list over them.
        const auto takeProperties = [&](const std::vector<PropertyRecord>& properties) {
            for (const PropertyRecord& property : properties) {
                if (property.arrayIndex != 0) continue;
                const std::string name = asciiFolded(property.name); // as the map's author typed it
                if (const auto* location = std::get_if<std::array<float, 3>>(&property.value);
                    location && name == "location")
                    view.location = *location;
                if (const auto* flag = std::get_if<bool>(&property.value); flag && name == "bhighdetail") high = *flag;
            }
        };
        takeProperties(placements.classes[actor.classIndex].defaults);
        takeProperties(actor.properties);
        any = view;
        if (high) highDetail = view;
    }
    return highDetail ? highDetail : any;
}

std::optional<SkyView> skyViewOf(const Bundle& bundle) {
    if (!bundle.placements) return std::nullopt;
    return skyViewOf(*bundle.placements);
}

std::array<float, 3> paintedSkyLight(const PaintedSky& sky, const std::array<double, 3>& d) noexcept {
    const double height = std::sqrt(std::clamp(std::abs(d[2]), 0.0, 1.0));
    // smoothstep(0.02, 0.25, d.z): the clouds thin out toward the horizon.
    const double x = std::clamp((d[2] - 0.02) / (0.25 - 0.02), 0.0, 1.0);
    const double cover = sky.clouds * (x * x * (3 - 2 * x));
    // UTA-0389: below the horizon, the sea -- the sky mirrored by Schlick's
    // share, over the top mixed toward the horizon.
    // UTA-0441: multiplied, as sky.glsl does, so every compiler bakes the same bits.
    const double oneMinusCos = 1.0 + std::min(d[2], 0.0);
    const double oneMinusCos5 = oneMinusCos * oneMinusCos * oneMinusCos * oneMinusCos * oneMinusCos;
    const double mirrored = d[2] < 0 ? PAINTED_SEA_R0 + (1 - PAINTED_SEA_R0) * oneMinusCos5 : 1.0;
    std::array<float, 3> out{};
    for (std::size_t c = 0; c < 3; ++c) {
        const double above = sky.horizon[c] + (sky.top[c] - sky.horizon[c]) * height;
        const double sea = sky.top[c] + (sky.horizon[c] - sky.top[c]) * PAINTED_SEA_MIX;
        const double gradient = sea + (above - sea) * mirrored;
        out[c] = static_cast<float>(gradient + (PAINTED_SKY_CLOUD - gradient) * cover);
    }
    return out;
}

} // namespace uta::ubundle
