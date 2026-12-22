// UTA-0470: the explosions a frame draws -- a fireball, smoke, sparks and a
// shockwave, and the flash each throws on the level.
//
// Renderer.h includes this, so no Vulkan or glm type may appear in it
// (UTA-0014 INV-2). Renderer::setBlasts takes them; blast.vert makes every
// particle from a blast's seed and age, so the caller keeps nothing else.

#pragma once

#include <array>
#include <cstdint>

namespace uta::urender {

struct Blast {
    /// Its colours. blast.glsl's LOOK_* are these, in this order.
    enum class Look : std::uint8_t { Fire, Shock, Slime };
    std::array<float, 3> centre{}; ///< world units
    float radius = 100;            ///< how far it reaches; nothing is drawn at 0 or less
    float age = 0;                 ///< seconds since it went off
    std::uint32_t seed = 0;        ///< two blasts with one seed look alike
    Look look = Look::Fire;
};

/// Seconds a blast stays on screen; past it nothing of it is drawn.
inline constexpr double BLAST_SECONDS = 1.3;

} // namespace uta::urender
