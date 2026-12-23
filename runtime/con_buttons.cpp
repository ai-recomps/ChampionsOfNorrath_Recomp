// See con_buttons.h. The idea (a font's button glyphs redrawn when the player's pad is an Xbox's) is from
// ChampionsReborn's rta_glyphs / rta_keys (MIT); the code is not: CoN's native renderer decodes the font from the EE's
// memory, so the variant is made from the decoded texels, with no GS swizzle to undo and nothing written back.
#include "con_buttons.h"

#include <atomic>
#include <cstring>
#include <mutex>
#include <unordered_map>

namespace con::buttons
{
    namespace
    {
        std::atomic<bool> g_xbox{false};

        // A 5x7 bitmap per label letter, rows top to bottom, bit 4 the left column.
        struct Letter
        {
            char c;
            uint8_t rows[7];
        };
        constexpr Letter kLetters[] = {
            {'A', {0x0e, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11}}, {'B', {0x1e, 0x11, 0x11, 0x1e, 0x11, 0x11, 0x1e}},
            {'L', {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1f}}, {'R', {0x1e, 0x11, 0x11, 0x1e, 0x14, 0x12, 0x11}},
            {'S', {0x0f, 0x10, 0x10, 0x0e, 0x01, 0x01, 0x1e}}, {'T', {0x1f, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}},
            {'X', {0x11, 0x11, 0x0a, 0x04, 0x0a, 0x11, 0x11}}, {'Y', {0x11, 0x11, 0x0a, 0x04, 0x04, 0x04, 0x04}},
        };

        // The PlayStation glyphs of the UI font by character, and what replaces each. `face`: a disc with one big letter
        // in the Xbox button's colour; else a key with a small label (the bezel kept, the label light).
        struct Glyph
        {
            uint16_t character;
            const char *label;
            uint32_t colour; // 0xBBGGRR
            bool face;
        };
        constexpr Glyph kGlyphs[] = {
            {123, "B", 0x3b46e5, true},  // Circle, the right button
            {124, "Y", 0x30c2f2, true},  // Triangle, the top
            {125, "X", 0xe0873d, true},  // Square, the left
            {126, "A", 0x4ac06c, true},  // Cross, the bottom
            {131, "LB", 0xd8d8d8, false}, {132, "LT", 0xd8d8d8, false}, {133, "RB", 0xd8d8d8, false},
            {134, "RT", 0xd8d8d8, false}, {135, "RS", 0xd8d8d8, false}, {136, "LS", 0xd8d8d8, false},
        };

        struct Rect
        {
            int u0, v0, u1, v1;
        };

        int16_t s16(const uint8_t *rdram, uint32_t address)
        {
            int16_t value;
            std::memcpy(&value, rdram + (address & 0x1ffffffu), 2);
            return value;
        }

        uint32_t u32(const uint8_t *rdram, uint32_t address)
        {
            uint32_t value;
            std::memcpy(&value, rdram + (address & 0x1ffffffu), 4);
            return value;
        }

        // The glyph's rectangle in the texture, if the font has it as a button: a record for the character, a size a button
        // has, and texels mostly drawn (the PlayStation art is there, not a blank or another font's glyph).
        bool locate(const uint8_t *rdram, uint32_t font, const bozo::render::Texture &texture, const Glyph &glyph, Rect &out)
        {
            const int32_t count = s16(rdram, font);
            const uint32_t table = u32(rdram, font + 8);
            if (count <= 0 || count > 1024 || table < 0x100000u || table >= 0x2000000u)
                return false;
            const int32_t index = s16(rdram, font + 0x14 + glyph.character * 2u);
            if (index <= 0 || index >= count)
                return false;
            const uint32_t record = table + uint32_t(index) * 16u;
            if (uint16_t(s16(rdram, record)) != glyph.character)
                return false;
            out = {s16(rdram, record + 2), s16(rdram, record + 6), s16(rdram, record + 4), s16(rdram, record + 8)};
            const int w = out.u1 - out.u0, h = out.v1 - out.v0;
            if (out.u0 < 0 || out.v0 < 0 || out.u1 > int(texture.width) || out.v1 > int(texture.height) || w < 16 || w > 32 || h < 16 ||
                h > 32)
                return false;
            int drawn = 0;
            for (int y = out.v0; y < out.v1; ++y)
                for (int x = out.u0; x < out.u1; ++x)
                    drawn += (texture.rgba[size_t(y) * texture.width + size_t(x)] >> 24) != 0;
            return drawn * 10 >= w * h * 6;
        }

        void redraw(bozo::render::Texture &texture, const Rect &r, const Glyph &glyph)
        {
            const int w = r.u1 - r.u0, h = r.v1 - r.v0;
            const size_t length = std::strlen(glyph.label);
            const int scale = glyph.face && length == 1 ? 2 : 1;
            const int width = int(length) * 5 * scale + int(length - 1) * 2 * scale, height = 7 * scale;
            const int left = (w - width) / 2, top = (h - height) / 2;
            // The disc or key keeps its outline (the texels' alpha) and is filled evenly dark.
            const uint32_t fill = glyph.face ? 0x2a2a2au : 0x2c2a25u;
            const uint32_t ink = glyph.colour;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    uint32_t &texel = texture.rgba[size_t(r.v0 + y) * texture.width + size_t(r.u0 + x)];
                    if (texel >> 24)
                        texel = (texel & 0xff000000u) | fill;
                }
            for (size_t k = 0; k < length; ++k)
                for (const Letter &letter : kLetters)
                    if (letter.c == glyph.label[k])
                        for (int row = 0; row < 7 * scale; ++row)
                            for (int column = 0; column < 5 * scale; ++column)
                                if (letter.rows[row / scale] >> (4 - column / scale) & 1) {
                                    const int x = left + int(k) * 7 * scale + column, y = top + row;
                                    uint32_t &texel = texture.rgba[size_t(r.v0 + y) * texture.width + size_t(r.u0 + x)];
                                    texel = (texel & 0xff000000u) | ink;
                                }
        }

        struct Variant
        {
            std::shared_ptr<const bozo::render::Texture> base; // the texture it was made from (kept, so a new one is never at its address)
            std::shared_ptr<const bozo::render::Texture> texture;
        };
        std::mutex g_lock;
        std::unordered_map<uint64_t, Variant> g_variants;
    }

    void setXbox(bool xbox) { g_xbox.store(xbox, std::memory_order_relaxed); }
    bool xbox() { return g_xbox.load(std::memory_order_relaxed); }

    std::shared_ptr<const bozo::render::Texture> fontTexture(const uint8_t *rdram, uint32_t font,
                                                             const std::shared_ptr<const bozo::render::Texture> &base)
    {
        if (!base || !base->width || base->rgba.size() < size_t(base->width) * base->height)
            return base;
        std::lock_guard<std::mutex> lock(g_lock);
        Variant &variant = g_variants[base->key];
        if (variant.base != base) {
            variant.base = base;
            variant.texture = base;
            auto copy = std::make_shared<bozo::render::Texture>(*base);
            bool any = false;
            for (const Glyph &glyph : kGlyphs) {
                Rect rect;
                if (!locate(rdram, font, *base, glyph, rect))
                    continue;
                redraw(*copy, rect, glyph);
                any = true;
            }
            if (any) {
                copy->key = base->key ^ 0x58424f5800000000ull;
                copy->version = 1;
                variant.texture = std::move(copy);
            }
        }
        return variant.texture;
    }
}
