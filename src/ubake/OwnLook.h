// Whether a material carries its own look -- UTA-0661.
//
// THE LOOK THE BAKE MADE DECIDES, never the texture's class. A liquid or
// FireTexture whose look could not be read draws its still as any texture
// does (UTA-0105 SS 6, UTA-0286 SS 6), so it is judged for tiling (UTA-0277
// SS 4.2 step 1), may be green (UTA-0293 SS 4.1) and may be a pane (UTA-0272).

#pragma once

#include "ubundle/Bundle.h"

#include <optional>

namespace uta::ubake {

/// True when the bake made a liquid, flame or fire look for the material.
[[nodiscard]] inline bool carriesOwnLook(const std::optional<ubundle::LiquidLook>& liquid,
                                         const std::optional<ubundle::FlameLook>& flame,
                                         const std::optional<ubundle::FireLook>& fire) noexcept {
    return liquid.has_value() || flame.has_value() || fire.has_value();
}

[[nodiscard]] inline bool carriesOwnLook(const ubundle::MaterialRecord& record) noexcept {
    return carriesOwnLook(record.liquid, record.flame, record.fire);
}

} // namespace uta::ubake
