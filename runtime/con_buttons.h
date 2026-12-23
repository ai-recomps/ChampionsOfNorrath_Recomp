// Xbox button prompts: the game draws its PlayStation buttons as characters of its UI font (123-126 the face buttons,
// 131-136 the shoulders and sticks); when the player last used a non-PlayStation pad, the font's texture is drawn with
// A/B/X/Y, LB/RB/LT/RT and LS/RS in their place. The EE's copy of the font is never written: a variant of the decoded
// texture is made, so the PlayStation art is back the moment the style changes, saves and states are untouched.
#pragma once

#include "bozo/render/texture.h"

#include <cstdint>
#include <memory>

namespace con::buttons
{
    // Any thread (the window's event watch sets it, the game thread reads it). PlayStation at first.
    void setXbox(bool xbox);
    bool xbox();

    // The font's texture with its button glyphs redrawn as Xbox's. Returns `base` itself when a glyph's record or pixels
    // are not the PlayStation art it expects (another font, a font not loaded, a changed layout): nothing is guessed.
    std::shared_ptr<const bozo::render::Texture> fontTexture(const uint8_t *rdram, uint32_t font,
                                                             const std::shared_ptr<const bozo::render::Texture> &base);
}
