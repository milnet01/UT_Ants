// LightAt.h's reading.

#include "LightAt.h"

namespace uta::dump {

std::vector<ubundle::Light> darkCheckLights(const std::vector<ubundle::Light>& lights, float levelBrightness) {
    std::vector<ubundle::Light> kept;
    for (ubundle::Light light : lights) {
        if (!ubundle::litDirectly(light) || light.specialLit) continue;
        light.levelBrightness = levelBrightness;
        kept.push_back(light);
    }
    return kept;
}

LightReading readLightAt(const ubundle::CollisionTree& tree, const std::vector<ubundle::Light>& lights,
                         const uworld::Vec3& x) {
    LightReading reading;
    if (!uworld::isEmpty(tree, x)) {
        reading.solid = true;
        return reading;
    }
    for (const ubundle::Light& light : lights) {
        const uworld::Vec3 from = ubake::litFrom(light, x);
        const uworld::Vec3 toward = from - x;
        const double distance = uworld::length(toward);
        // Past its reach a light puts nothing, so no ray is cast for it.
        if (light.effect != ubundle::SUN_EFFECT && distance >= ubundle::worldLightRadius(light.radius)) continue;
        // Facing the light, so the incidence is 1; at the light itself, any way.
        const uworld::Vec3 facing = distance > 0 ? toward * (1 / distance) : uworld::Vec3{0, 0, 1};
        const ubake::Rgb lit = ubake::lightAt(light, x, facing);
        if (lit.r <= 0 && lit.g <= 0 && lit.b <= 0) continue;
        if (uworld::trace(tree, x, from).fraction < 1) continue;
        reading.rgb.r += lit.r;
        reading.rgb.g += lit.g;
        reading.rgb.b += lit.b;
    }
    return reading;
}

} // namespace uta::dump
