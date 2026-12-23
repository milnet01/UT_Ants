// Painter.h says what this is.

#include "Painter.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace uta::client {

Painter::Texture Painter::upload(const std::vector<std::uint8_t>& coverage, int width, int height) const {
    std::vector<std::uint8_t> pixels(coverage.size() * 4, 0xFF);
    for (std::size_t i = 0; i < coverage.size(); ++i) pixels[i * 4 + 3] = coverage[i];
    Texture texture(SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, width, height));
    if (texture == nullptr) return texture;
    SDL_UpdateTexture(texture.get(), nullptr, pixels.data(), width * 4);
    SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(texture.get(), SDL_SCALEMODE_NEAREST); // always drawn at its own size
    return texture;
}

const Painter::Glyph& Painter::glyph(const Font& font, float size, char32_t codepoint) {
    const auto [at, isNew] = glyphs_.try_emplace(std::tuple(&font, size, codepoint));
    if (isNew) {
        const GlyphPicture picture = font.picture(codepoint, size);
        at->second.left = picture.left;
        at->second.top = picture.top;
        at->second.width = picture.width;
        at->second.height = picture.height;
        if (!picture.coverage.empty()) at->second.texture = upload(picture.coverage, picture.width, picture.height);
    }
    return at->second;
}

float Painter::text(const Font& font, float size, SDL_Color colour, float x, float middle, std::string_view line) {
    const float baseline = std::round(middle + font.capHeight(size) / 2.0f);
    while (!line.empty()) {
        const Character at = firstCharacter(line);
        line.remove_prefix(at.bytes);
        const Glyph& drawn = glyph(font, size, at.codepoint);
        if (drawn.texture != nullptr) {
            const SDL_FRect to{std::round(x) + static_cast<float>(drawn.left), baseline + static_cast<float>(drawn.top),
                               static_cast<float>(drawn.width), static_cast<float>(drawn.height)};
            SDL_SetTextureColorMod(drawn.texture.get(), colour.r, colour.g, colour.b);
            SDL_RenderTexture(renderer_, drawn.texture.get(), nullptr, &to);
        }
        x += font.advance(at.codepoint, line.empty() ? 0 : firstCharacter(line).codepoint, size);
    }
    return x;
}

SDL_Texture* Painter::disc(int radius) {
    const auto [at, isNew] = discs_.try_emplace(radius);
    if (isNew) {
        const int side = radius * 2;
        const float centre = static_cast<float>(radius);
        std::vector<std::uint8_t> coverage;
        coverage.reserve(static_cast<std::size_t>(side) * static_cast<std::size_t>(side));
        for (int y = 0; y < side; ++y) {
            for (int x = 0; x < side; ++x) {
                const float away = std::hypot(static_cast<float>(x) + 0.5f - centre, static_cast<float>(y) + 0.5f - centre);
                const float covered = std::clamp(centre + 0.5f - away, 0.0f, 1.0f);
                coverage.push_back(static_cast<std::uint8_t>(covered * 255.0f + 0.5f));
            }
        }
        at->second = upload(coverage, side, side);
    }
    return at->second.get();
}

void Painter::panel(const SDL_FRect& area, float radius, SDL_Color colour) {
    const SDL_FRect to{std::round(area.x), std::round(area.y), std::round(area.w), std::round(area.h)};
    if (to.w < 1.0f || to.h < 1.0f) return;
    SDL_SetRenderDrawColor(renderer_, colour.r, colour.g, colour.b, SDL_ALPHA_OPAQUE);
    const int corner = static_cast<int>(std::min({radius, to.w / 2.0f, to.h / 2.0f}));
    SDL_Texture* const round = corner >= 1 ? disc(corner) : nullptr;
    if (round == nullptr) {
        SDL_RenderFillRect(renderer_, &to);
        return;
    }
    SDL_SetTextureColorMod(round, colour.r, colour.g, colour.b);
    const float edge = static_cast<float>(corner);
    const float farX = to.x + to.w - edge, farY = to.y + to.h - edge;
    const auto quarter = [&](float fromX, float fromY, float x, float y) {
        const SDL_FRect from{fromX, fromY, edge, edge};
        const SDL_FRect at{x, y, edge, edge};
        SDL_RenderTexture(renderer_, round, &from, &at);
    };
    quarter(0.0f, 0.0f, to.x, to.y);
    quarter(edge, 0.0f, farX, to.y);
    quarter(0.0f, edge, to.x, farY);
    quarter(edge, edge, farX, farY);
    const SDL_FRect rest[] = {{to.x + edge, to.y, to.w - edge * 2.0f, to.h},
                              {to.x, to.y + edge, edge, to.h - edge * 2.0f},
                              {farX, to.y + edge, edge, to.h - edge * 2.0f}};
    SDL_RenderFillRects(renderer_, rest, 3);
}

void Painter::forget() {
    glyphs_.clear();
    discs_.clear();
}

} // namespace uta::client
