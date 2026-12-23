// Draws text and rounded panels with SDL's renderer -- UTA-0184. Part of the
// client's SDL half, so run by hand. Everything is in the output's own pixels.

#pragma once

#include "Font.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <map>
#include <memory>
#include <string_view>
#include <tuple>
#include <vector>

namespace uta::client {

class Painter {
public:
    explicit Painter(SDL_Renderer* renderer) : renderer_(renderer) {}

    /// Draws `line` from `x`, its capitals centred on `middle`. Returns the x
    /// where it ends.
    float text(const Font& font, float size, SDL_Color colour, float x, float middle, std::string_view line);

    /// Fills `area`, its corners rounded to `radius` or to half its smaller
    /// side if that is less.
    void panel(const SDL_FRect& area, float radius, SDL_Color colour);

    /// Frees what was rasterised: call it when the text size changes, or each
    /// size's glyphs would be kept.
    void forget();

private:
    struct Destroy {
        void operator()(SDL_Texture* texture) const { SDL_DestroyTexture(texture); }
    };
    using Texture = std::unique_ptr<SDL_Texture, Destroy>;
    struct Glyph {
        int left = 0, top = 0, width = 0, height = 0;
        Texture texture; ///< none for a blank such as a space
    };

    /// White, at `coverage`'s opacity, to be tinted as it is drawn.
    [[nodiscard]] Texture upload(const std::vector<std::uint8_t>& coverage, int width, int height) const;
    const Glyph& glyph(const Font& font, float size, char32_t codepoint);
    SDL_Texture* disc(int radius);

    SDL_Renderer* renderer_;
    std::map<std::tuple<const Font*, float, char32_t>, Glyph> glyphs_;
    std::map<int, Texture> discs_;
};

} // namespace uta::client
