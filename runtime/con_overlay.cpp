// The game's 2D drawn natively: what _textureDrawColor builds as GS packets goes to the renderer's overlay.
#include "con_overlay.h"

#include "con_buttons.h"
#include "con_characters.h"
#include "con_functions.h"
#include "con_loot.h"
#include "con_lights.h"
#include "con_textures.h"
#include "con_widescreen.h"
#include "con_world.h"

#include "bozo/context.h"
#include "bozo/render/renderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace con::overlay
{
    namespace
    {
        constexpr uint32_t kTextureDrawColor = 0x0016e658u;
        constexpr uint32_t kFontPrint = 0x00173958u, kFontScissor = 0x00172e88u;
        constexpr uint32_t kTextureDrawSuperColor = 0x0016e860u, kTextureDrawFloat = 0x0016d978u;
        constexpr uint32_t kRectangleDraw = 0x0016ec08u;
        constexpr uint32_t kRunHud = 0x001c2480u;
        constexpr uint32_t kItemGlow = 0x001bc488u;
        constexpr uint32_t kFontPrintCentered = 0x00174548u, kSavesTitleReturn = 0x0025517cu, kSavesTitleY = 0x5au;
        constexpr uint32_t kPickUpReturn = 0x001a256cu, kPlayerNumber = 0x3c0u; // playerItemScan's "Pick up ..."; of the Player in s3
        // Items' models by mesh id: {model name, texture name, ...}, 16 bytes each, all from the one lump.
        constexpr uint32_t kItemMeshes = 0x0031f540u, kItemMeshCount = 105u;
        constexpr const char *kItemLump = "equipmnt.lmp";
        constexpr int32_t kFrame = -0x3548;
        constexpr uint32_t kPlayerClass = 0x00408654u;
        constexpr uint32_t kPlayers = 0x00408600u, kPlayerSize = 0x5db0u, kWeight = 0x134u, kMostWeight = 0x138u;
        constexpr uint32_t kPanels = 0x0046a640u; // where each player's panel is across the screen
        constexpr uint32_t kFontEnd = 0x00172f88u;
        constexpr int32_t kFontsSkipped = -0x1324;
        constexpr int32_t kScreenRed = -0x35c4, kScreenGreen = -0x35c0, kScreenBlue = -0x35bc;
        constexpr int32_t kFontLayer = -0x1048, kScissorScroll = -0x35e0, kDisplayBlank = -0x35e4;
        constexpr int32_t kCurrentFont = -0x1064, kFontColour = -0x1068, kFontAlpha = -0x38d8;
        constexpr int32_t kSmallFont = -0x2d4c;
        constexpr int32_t kNoGlyph = 0x7ff;
        constexpr uint16_t kStoredAsFields = 0x0040;
        constexpr int32_t kFieldMode = -0x3544, kFullHeightMode = -0x357c;
        constexpr float kOriginX = 2048.0f - 320.0f, kOriginY = 2048.0f - 224.0f;
        constexpr size_t kMaxCached = 4096;

        std::unordered_map<uint64_t, std::shared_ptr<const bozo::render::Texture>> g_textures;

        uint32_t gpWord(const uint8_t *rdram, const R5900Context *ctx, int32_t offset)
        {
            uint32_t value;
            std::memcpy(&value, rdram + ((getRegU32(ctx, 28) + uint32_t(offset)) & 0x1ffffffu), 4);
            return value;
        }

        template <typename T>
        T guest(const uint8_t *rdram, uint32_t address)
        {
            T value;
            std::memcpy(&value, rdram + (address & 0x1ffffffu), sizeof(T));
            return value;
        }

        void interleaveFields(bozo::render::Texture &texture)
        {
            const std::vector<uint32_t> stacked = texture.rgba;
            const uint32_t field = texture.height / 2;
            for (uint32_t y = 0; y < field * 2; ++y)
                std::memcpy(&texture.rgba[size_t(y) * texture.width],
                            &stacked[size_t(y / 2 + (y & 1) * field) * texture.width], texture.width * 4u);
        }

        // Some textures with the flag hold one full-height picture (the inventory cursor), not two stacked fields: in a stacked
        // one row y is the picture's neighbour of row y + height / 2, so it differs from it about as much as from row y + 1
        // (up to 1.7 times in the inventory's noisy grid tiles; the cursor's halves differ 4.7 times as much).
        bool looksStacked(const bozo::render::Texture &texture)
        {
            const uint32_t field = texture.height / 2;
            const auto distance = [&](uint32_t a, uint32_t b) {
                uint64_t sum = 0;
                for (uint32_t x = 0; x < texture.width; ++x) {
                    const uint32_t p = texture.rgba[size_t(a) * texture.width + x], q = texture.rgba[size_t(b) * texture.width + x];
                    for (int shift = 0; shift < 32; shift += 8)
                        sum += uint64_t(std::abs(int((p >> shift) & 0xff) - int((q >> shift) & 0xff)));
                }
                return sum;
            };
            uint64_t fields = 0, rows = 0;
            for (uint32_t y = 0; y + 1 < field; ++y) {
                fields += distance(y, y + field);
                rows += distance(y, y + 1);
            }
            return fields <= 3 * rows;
        }

        std::shared_ptr<const bozo::render::Texture> lookUp(const uint8_t *rdram, const R5900Context *ctx, uint32_t address)
        {
            address &= 0x1ffffffu;
            uint16_t flags;
            std::memcpy(&flags, rdram + address + 8, 2);
            const bool interleave = (flags & kStoredAsFields) &&
                                    ((gpWord(rdram, ctx, kFieldMode) & 0xff) || gpWord(rdram, ctx, kFullHeightMode));
            const uint64_t key = con::textures::lumpKey(rdram, address) ^ uint64_t(interleave);
            if (const auto found = g_textures.find(key); found != g_textures.end())
                return found->second;
            auto texture = std::make_shared<bozo::render::Texture>();
            if (!con::textures::decodeLump(rdram, address, *texture))
                return nullptr;
            if (interleave && looksStacked(*texture))
                interleaveFields(*texture);
            texture->key = key;
            texture->version = 1;
            if (g_textures.size() >= kMaxCached)
                g_textures.clear();
            g_textures[key] = texture;
            return texture;
        }

        // The widescreen margins too.
        Clip wholeScreen()
        {
            const float margin = 320.0f * (con::widescreen::extent() - 1.0f);
            return {-margin, 0.0f, 640.0f + margin, 448.0f};
        }

        struct Pending
        {
            std::shared_ptr<const bozo::render::Texture> texture;
            int32_t layer = 0;
            std::vector<bozo::render::Vertex> vertices;
        };

        std::vector<Pending> g_pending, g_fontPending;
        Clip g_fontClip;

        bool g_hud = false;
        void drawQuad(std::vector<Pending> &queue, const std::shared_ptr<const bozo::render::Texture> &texture, int32_t layer,
                      Clip clip, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint32_t colour)
        {
            // Full-width fills (cinematic bars, loading frames) reach the widescreen edges, not the 4:3 middle.
            const float margin = 320.0f * (con::widescreen::extent() - 1.0f);
            if (margin > 0.0f && !texture && x0 <= 0.0f && x1 >= 639.0f) {
                x0 -= margin;
                x1 += margin;
                clip.x0 = std::min(clip.x0, -margin);
                clip.x1 = std::max(clip.x1, 640.0f + margin);
            }
            const float left = std::max(x0, clip.x0), top = std::max(y0, clip.y0);
            const float right = std::min(x1, clip.x1), bottom = std::min(y1, clip.y1);
            if (left >= right || top >= bottom || x1 <= x0 || y1 <= y0)
                return;
            const float du = (u1 - u0) / (x1 - x0), dv = (v1 - v0) / (y1 - y0);
            const float ul = u0 + (left - x0) * du, ur = u0 + (right - x0) * du;
            const float vt = v0 + (top - y0) * dv, vb = v0 + (bottom - y0) * dv;
            const auto corner = [&](float x, float y, float u, float v) {
                bozo::render::Vertex vertex;
                vertex.x = kOriginX + x;
                vertex.y = kOriginY + y;
                vertex.u = u;
                vertex.v = v;
                vertex.rgba = colour;
                return vertex;
            };
            queue.push_back({texture, layer,
                             {corner(left, top, ul, vt), corner(right, top, ur, vt), corner(left, bottom, ul, vb),
                              corner(right, top, ur, vt), corner(right, bottom, ur, vb), corner(left, bottom, ul, vb)}});
        }

        // Widescreen: runHUD's pieces (player panels) go to the nearer screen edge, not the 4:3 middle's; a piece across the middle stays.
        struct HudEdge
        {
            std::vector<Pending> &queue;
            const size_t from = queue.size();
            ~HudEdge()
            {
                const float margin = 320.0f * (con::widescreen::extent() - 1.0f);
                if (!g_hud || margin <= 0.0f || from >= queue.size())
                    return;
                float lo = 1e9f, hi = -1e9f;
                for (size_t i = from; i < queue.size(); ++i)
                    for (const auto &v : queue[i].vertices)
                        lo = std::min(lo, v.x), hi = std::max(hi, v.x);
                const float middle = kOriginX + 320.0f;
                const float shift = hi <= middle ? -margin : lo >= middle ? margin : 0.0f;
                for (size_t i = from; i < queue.size(); ++i)
                    for (auto &v : queue[i].vertices)
                        v.x += shift;
            }
        };

        std::vector<Print> *g_record = nullptr;
        uint32_t g_panels = 0;

        // The fraction of a pixel the game cut off the next piece's place.
        float g_nudgeX = 0.0f, g_nudgeY = 0.0f;
        struct Nudge
        {
            std::vector<Pending> &queue;
            const size_t from = queue.size();
            ~Nudge()
            {
                const float x = std::exchange(g_nudgeX, 0.0f), y = std::exchange(g_nudgeY, 0.0f);
                if (x != 0.0f || y != 0.0f)
                    for (size_t i = from; i < queue.size(); ++i)
                        for (auto &v : queue[i].vertices)
                            v.x += x, v.y += y;
            }
        };

        void textureDrawColor(uint8_t *rdram, R5900Context *ctx, Runtime *)
        {
            const HudEdge edge{g_pending};
            const Nudge nudge{g_pending};
            if (const auto texture = g_record ? nullptr : lookUp(rdram, ctx, getRegU32(ctx, 4))) {
                // The game's draws one line lower than asked; boxes ask one line higher for their corners, not for their sides.
                // A picture from the top of the screen still starts there: a TV hid the line this left open.
                const float x = float(int32_t(getRegU32(ctx, 5))), y = float(int32_t(getRegU32(ctx, 6)));
                drawQuad(g_pending, texture, int32_t(getRegU32(ctx, 7)), Clip{}, x, y == 0.0f ? y : y + 1.0f, x + float(texture->width),
                         y + 1.0f + float(texture->height), 0, 0, 1, 1, getRegU32(ctx, 8));
            }
            ctx->pc = getRegU32(ctx, 31);
        }

        void textureDrawSuperColor(uint8_t *rdram, R5900Context *ctx, Runtime *)
        {
            const HudEdge edge{g_pending};
            if (const auto texture = g_record ? nullptr : lookUp(rdram, ctx, getRegU32(ctx, 4))) {
                const uint32_t stack = getRegU32(ctx, 29);
                const int32_t scroll = int32_t(gpWord(rdram, ctx, kScissorScroll));
                Clip clip;
                clip.x0 = float(std::max(int32_t(getRegU32(ctx, 9)), 0));
                clip.y0 = float(std::max(int32_t(getRegU32(ctx, 10)) - scroll, 0));
                // Exclusive, as the field-mode path writes SCISSOR (2 x1 - 1): tiled boxes start their edge pieces on x1 / y1,
                // and counting that line in drew it twice (a dark seam inside the box's right and bottom).
                clip.x1 = float(std::min(int32_t(getRegU32(ctx, 11)), 640));
                clip.y1 = float(std::min(int32_t(guest<uint32_t>(rdram, stack)) - scroll, 448));
                const bool flipU = guest<int8_t>(rdram, stack + 8) != 0, flipV = guest<int8_t>(rdram, stack + 0x10) != 0;
                const float x = float(int32_t(getRegU32(ctx, 5))), y = float(int32_t(getRegU32(ctx, 6)));
                drawQuad(g_pending, texture, int32_t(getRegU32(ctx, 7)), clip, x, y, x + float(texture->width), y + float(texture->height),
                         flipU ? 1.0f : 0.0f, flipV ? 1.0f : 0.0f, flipU ? 0.0f : 1.0f, flipV ? 0.0f : 1.0f, getRegU32(ctx, 8));
            }
            ctx->pc = getRegU32(ctx, 31);
        }

        void textureDrawFloat(uint8_t *rdram, R5900Context *ctx, Runtime *)
        {
            const HudEdge edge{g_pending};
            if (const auto texture = g_record ? nullptr : lookUp(rdram, ctx, getRegU32(ctx, 4))) {
                const float x = ctx->f[12], y = ctx->f[13];
                drawQuad(g_pending, texture, int32_t(getRegU32(ctx, 5)), Clip{}, x, y, x + float(texture->width) * ctx->f[14],
                         y + float(texture->height) * ctx->f[15], 0, 0, 1, 1, getRegU32(ctx, 6));
            }
            ctx->pc = getRegU32(ctx, 31);
        }

        void rectangleDraw(uint8_t *, R5900Context *ctx, Runtime *)
        {
            const HudEdge edge{g_pending};
            const float x0 = float(int32_t(getRegU32(ctx, 4))), y0 = float(int32_t(getRegU32(ctx, 5)));
            const float x1 = float(int32_t(getRegU32(ctx, 6))), y1 = float(int32_t(getRegU32(ctx, 7)));
            drawQuad(g_pending, nullptr, int32_t(getRegU32(ctx, 8)), Clip{}, x0, y0, x1, y1, 0, 0, 0, 0, getRegU32(ctx, 9));
            ctx->pc = getRegU32(ctx, 31);
        }

        // What the player carries and can carry, under their bars, behind the inventory's scales; yellow from three quarters,
        // red when it is too much.
        void weight(const uint8_t *rdram, const R5900Context *ctx, uint32_t player)
        {
            const uint32_t at = kPlayers + player * kPlayerSize;
            const float now = guest<float>(rdram, at + kWeight), most = guest<float>(rdram, at + kMostWeight);
            char text[48];
            std::snprintf(text, sizeof text, "%.1f/%d", double(now), int(most));
            const uint32_t colour = now > most ? 0x803030f0u : now >= most * 0.75f ? 0x8030c0e0u : 0x80a0a0a0u;
            const float left = float(guest<int32_t>(rdram, kPanels + player * 4u)) + 9.0f; // the panel's own left edge
            const HudEdge edge{g_pending};
            label(rdram, ctx, 6, left + 25, 79, std::u16string(text, text + std::strlen(text)), colour, 0.75f);
            picture(6, icon(Icon::Scales), left, 80, left + 21, 98);
        }

        // shortcut: a runHUD that yields mid-way finishes unflagged (its rest stays in the 4:3 middle), if that shows, flag the resume too.
        void runHud(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t player = getRegU32(ctx, 4);
            const size_t before = g_pending.size();
            g_hud = true;
            runHUD__Fi_0x1c2480(rdram, ctx, rt);
            if (player < 4u && g_pending.size() > before) {
                g_panels |= 1u << player;
                // After a potion or a shot the game shows what is left right under the bars: the weight makes way.
                if (std::none_of(g_pending.begin() + std::ptrdiff_t(before), g_pending.end(), [](const Pending &piece) {
                        const float top = piece.vertices.empty() ? 0.0f : piece.vertices[0].y - kOriginY;
                        return top >= 80.0f && top < 100.0f;
                    }))
                    weight(rdram, ctx, player);
            }
            g_hud = false;
        }

        void fontEnd(uint8_t *rdram, R5900Context *ctx, Runtime *)
        {
            if (!(gpWord(rdram, ctx, kFontsSkipped) & 0xff))
                g_pending.insert(g_pending.end(), g_fontPending.begin(), g_fontPending.end());
            g_fontPending.clear();
            g_fontClip = Clip{};
            ctx->pc = getRegU32(ctx, 31);
        }

        void fontScissor(uint8_t *, R5900Context *ctx, Runtime *)
        {
            g_fontClip.x0 = float(int32_t(getRegU32(ctx, 4)));
            g_fontClip.y0 = float(int32_t(getRegU32(ctx, 5)));
            g_fontClip.x1 = float(int32_t(getRegU32(ctx, 6))) + 1.0f;
            g_fontClip.y1 = float(int32_t(getRegU32(ctx, 7))) + 1.0f;
            ctx->pc = getRegU32(ctx, 31);
        }

        int32_t glyphOf(const uint8_t *rdram, uint32_t font, uint16_t character)
        {
            if (character < 0x100) {
                const int16_t mapped = guest<int16_t>(rdram, font + 0x14 + character * 2u);
                return mapped >= 0 ? mapped : guest<uint16_t>(rdram, font + 0x6e);
            }
            const int32_t count = guest<int16_t>(rdram, font);
            const uint32_t table = guest<uint32_t>(rdram, font + 8);
            for (int32_t i = 0; i < count; ++i)
                if (guest<uint16_t>(rdram, table + uint32_t(i) * 16u) == character)
                    return i;
            return 0;
        }

        float kerning(const uint8_t *rdram, uint32_t font, int32_t first, int32_t previous, int32_t glyph)
        {
            const uint32_t table = guest<uint32_t>(rdram, font + 0xc);
            for (uint32_t record = table + uint32_t(first) * 6u; guest<uint16_t>(rdram, record + 2) == uint16_t(glyph); record += 6u)
                if (guest<uint16_t>(rdram, record) == uint16_t(previous))
                    return float(guest<int16_t>(rdram, record + 4)) * 0.5f;
            return 0.0f;
        }

        // Text in `font` at x, top: characters from `next` until it gives 0, their quads added to `queue`. The width drawn.
        template <typename Next>
        float drawText(const uint8_t *rdram, const R5900Context *ctx, std::vector<Pending> &queue, uint32_t font, int32_t layer,
                       const Clip &clip, float left, int32_t top, Next next, uint32_t colour)
        {
            auto texture = lookUp(rdram, ctx, guest<uint32_t>(rdram, font + 0x10));
            if (!texture)
                return 0.0f;
            if (con::buttons::xbox())
                texture = con::buttons::fontTexture(rdram, font, texture);
            const uint32_t table = guest<uint32_t>(rdram, font + 8);
            const float width = float(texture->width), height = float(texture->height);
            float x = left;
            int32_t previous = -1;
            while (const uint16_t c = next()) {
                if (c == '\n') {
                    previous = kNoGlyph;
                    continue;
                }
                const int32_t glyph = glyphOf(rdram, font, c);
                if (glyph <= 0) {
                    x += float(guest<int16_t>(rdram, table + 0xc));
                    previous = glyph;
                    continue;
                }
                const uint32_t record = table + uint32_t(glyph) * 16u;
                const int32_t u0 = guest<int16_t>(rdram, record + 2), v0 = guest<int16_t>(rdram, record + 6);
                const int32_t u1 = guest<int16_t>(rdram, record + 4), v1 = guest<int16_t>(rdram, record + 8);
                const int32_t first = guest<int16_t>(rdram, record + 0xe);
                if (first >= 0)
                    x += kerning(rdram, font, first, previous, glyph);
                const float y = float(top + guest<int16_t>(rdram, record + 0xa));
                uint32_t tint = colour;
                if (uint32_t(glyph - 0x5b) < 0xeu) {
                    const uint32_t alpha = gpWord(rdram, ctx, kFontAlpha);
                    tint = (alpha == 0xffffffffu ? colour >> 24 : alpha) << 24 | 0x606060u;
                }
                drawQuad(queue, texture, layer, clip, x, y, x + float(u1 - u0), y + float(v1 - v0), float(u0) / width, float(v0) / height,
                         float(u1) / width, float(v1) / height, tint);
                x += float(guest<int16_t>(rdram, record + 0xc));
                previous = glyph;
            }
            return x - left;
        }

        // fontPrint's drawing: the current font and layer, `left` characters of `text` at x, top in `colour`.
        void printText(const uint8_t *rdram, const R5900Context *ctx, int32_t x, int32_t top, uint32_t text, uint32_t left, uint32_t colour)
        {
            if (uint32_t(top + 0x64) >= 0x385u)
                return;
            const auto next = [&]() -> uint16_t {
                if (!left)
                    return 0;
                --left;
                text += 2;
                return guest<uint16_t>(rdram, text - 2);
            };
            drawText(rdram, ctx, g_fontPending, gpWord(rdram, ctx, kCurrentFont), int32_t(gpWord(rdram, ctx, kFontLayer)), g_fontClip,
                     float(x), top, next, colour);
        }

        // The save list's title lies on the top border of the list's box, which is drawn over it; and an item's name has the
        // colour of its rarity where the game offers it, as in its box.
        void fontPrintCentered(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            if (getRegU32(ctx, 31) == kSavesTitleReturn)
                setRegU32(ctx, 5, kSavesTitleY);
            if (getRegU32(ctx, 31) == kPickUpReturn)
                if (const uint32_t colour = con::loot::offered(guest<uint32_t>(rdram, getRegU32(ctx, 19) + kPlayerNumber))) {
                    const uint32_t at = (getRegU32(ctx, 28) + uint32_t(kFontColour)) & 0x1ffffffu;
                    std::memcpy(rdram + at, &colour, 3); // its brightness, the high byte, stays
                }
            fontPrintCenteredu__FiiPUsi_0x174548(rdram, ctx, rt);
        }

        void fontPrint(uint8_t *rdram, R5900Context *ctx, Runtime *)
        {
            const HudEdge edge{g_fontPending};
            const Nudge nudge{g_fontPending};
            ctx->pc = getRegU32(ctx, 31);
            if (g_record) {
                Print &out = g_record->emplace_back(Print{int32_t(getRegU32(ctx, 4)), int32_t(getRegU32(ctx, 5)), {}, gpWord(rdram, ctx, kFontColour)});
                const uint32_t text = getRegU32(ctx, 6), count = std::min(getRegU32(ctx, 7), 256u);
                for (uint32_t i = 0; i < count && guest<uint16_t>(rdram, text + i * 2); ++i)
                    out.text += char16_t(guest<uint16_t>(rdram, text + i * 2));
                return;
            }
            printText(rdram, ctx, int32_t(getRegU32(ctx, 4)), int32_t(getRegU32(ctx, 5)), getRegU32(ctx, 6), getRegU32(ctx, 7),
                      gpWord(rdram, ctx, kFontColour));
        }
    }

    namespace
    {
        // The full-screen picture of the last frame (its textures' keys combined, 0 none) and the brightness it had.
        uint64_t g_picture = 0;
        float g_pictureLevel = 0.0f;
        bool g_pictureHeld = false;

        // The present pass multiplies the frame by the screen colour (0x80 is unchanged): fades to black and flashes.
        void fade(const uint8_t *rdram, const R5900Context *ctx, uint64_t picture)
        {
            float level = 0.0f;
            for (const int32_t offset : {kScreenRed, kScreenGreen, kScreenBlue})
                level += float(int32_t(gpWord(rdram, ctx, offset))) / (3.0f * 128.0f);
            // The next scene's fade in starts, and starts over, while the loading picture is still up: the picture went
            // dark at once, flickered and came up again. It keeps its brightness until it goes; a real fade out is gradual.
            const bool dropped = level < g_pictureLevel - (g_pictureHeld ? 0.0f : 0.25f);
            g_pictureHeld = picture && picture == g_picture && level > 0.0f && dropped;
            if (g_pictureHeld)
                level = g_pictureLevel;
            g_picture = picture;
            g_pictureLevel = level;
            if (std::fabs(level - 1.0f) < 0.005f)
                return;
            bozo::render::Material material;
            material.textured = false;
            material.depthTest = false;
            material.depthWrite = false;
            uint32_t colour;
            if (level < 1.0f) {
                material.blend = bozo::render::Material::Blend::DestinationBySource;
                colour = uint32_t(std::clamp(level, 0.0f, 1.0f) * 128.0f) << 24;
            } else {
                material.blend = bozo::render::Material::Blend::Additive;
                colour = uint32_t(std::clamp(level - 1.0f, 0.0f, 1.0f) * 128.0f) << 24 | 0x808080u;
            }
            const auto corner = [&](float x, float y) {
                bozo::render::Vertex vertex;
                vertex.x = kOriginX + x;
                vertex.y = kOriginY + y;
                vertex.rgba = colour;
                return vertex;
            };
            const float margin = 320.0f * (con::widescreen::extent() - 1.0f), left = -margin, right = 640.0f + margin;
            const bozo::render::Vertex quad[6] = {corner(left, 0), corner(right, 0), corner(left, 448),
                                                  corner(right, 0), corner(right, 448), corner(left, 448)};
            bozo::render::Renderer::instance().drawOverlay(material, quad, 6u, nullptr);
        }
    }

    void endFrame(const uint8_t *rdram, const R5900Context *ctx)
    {
        auto &renderer = bozo::render::Renderer::instance();
        // A 2D-only frame whose pictures span the screen (logos, loading pictures, drawn whole or in strips) is
        // stretched to 16:9 (bars beside it on a wider picture): nothing wider exists on the disc, and 4:3 on black reads as broken.
        float left = 640.0f, right = 0.0f;
        for (const Pending &pending : g_pending)
            if (pending.texture)
                for (const auto &vertex : pending.vertices) {
                    left = std::min(left, vertex.x - kOriginX);
                    right = std::max(right, vertex.x - kOriginX);
                }
        const bool stretch = left <= 0.5f && right >= 639.5f && !con::world::published();
        if (int32_t(gpWord(rdram, ctx, kDisplayBlank)) <= 0) {
            // drawAddToList puts a 2D packet at the front of its layer's list: last queued, first drawn.
            std::reverse(g_pending.begin(), g_pending.end());
            std::stable_sort(g_pending.begin(), g_pending.end(), [](const Pending &a, const Pending &b) { return a.layer < b.layer; });
            for (const Pending &pending : g_pending) {
                bozo::render::Material material;
                material.blend = bozo::render::Material::Blend::Alpha;
                if (pending.texture) {
                    material.tex0 = pending.texture->key;
                    material.alphaTest = true;
                    material.alphaRef = 1;
                } else {
                    material.textured = false;
                    material.directColour = true;
                }
                material.depthTest = false;
                material.depthWrite = false;
                material.clampU = material.clampV = true;
                renderer.drawOverlay(material, pending.vertices.data(), uint32_t(pending.vertices.size()), pending.texture);
            }
        }
        uint64_t picture = 0;
        if (stretch)
            for (const Pending &pending : g_pending)
                if (pending.texture)
                    picture = picture * 31u + pending.texture->key;
        g_pending.clear();
        fade(rdram, ctx, picture);
        bozo::render::Screen screen;
        const float wide = con::widescreen::extent(), extent = stretch ? std::max(1.0f, wide * 0.75f) : wide;
        screen.originX = kOriginX - 320.0f * (extent - 1.0f);
        screen.originY = kOriginY;
        screen.width = 640.0f * extent;
        screen.height = 448.0f;
        renderer.publishOverlay(screen);
    }

    void drawBackdrop()
    {
        static constexpr float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        auto &renderer = bozo::render::Renderer::instance();
        const float margin = 320.0f * (con::widescreen::extent() - 1.0f);
        // Last queued, first drawn, as endFrame does; the 3D frame's screen is centred and twice as wide in x.
        for (auto it = g_pending.rbegin(); it != g_pending.rend(); ++it) {
            if (it->layer != 0 || !it->texture)
                continue;
            bozo::render::Material material;
            material.blend = bozo::render::Material::Blend::Alpha;
            material.tex0 = it->texture->key;
            material.alphaTest = true;
            material.alphaRef = 1;
            material.depthTest = false;
            material.depthWrite = false;
            material.clampU = material.clampV = true;
            std::vector<bozo::render::Vertex> vertices = it->vertices;
            // A picture at the 4:3 edge goes on into the widescreen margin: a panel mirrored, a header strip (its tab icon
            // would show twice) by its edge column.
            const auto extend = [&](size_t edge, size_t inner, float to) {
                const auto &a = it->vertices[edge], &b = it->vertices[inner];
                const float top = a.y, bottom = it->vertices[4].y, v0 = a.v, v1 = it->vertices[4].v;
                const float u = bottom - top > 100.0f ? a.u + (b.u - a.u) * (to - a.x) / (a.x - b.x) : a.u;
                const auto corner = [&](bool outer, bool low) {
                    auto v = a;
                    v.x = outer ? to : a.x;
                    v.u = outer ? u : a.u;
                    v.y = low ? bottom : top;
                    v.v = low ? v1 : v0;
                    return v;
                };
                vertices.insert(vertices.end(), {corner(false, false), corner(true, false), corner(false, true),
                                                 corner(true, false), corner(true, true), corner(false, true)});
            };
            if (vertices.size() == 6) {
                if (vertices[0].x <= kOriginX + 0.5f)
                    extend(0, 1, kOriginX - margin);
                if (vertices[1].x >= kOriginX + 638.5f)
                    extend(1, 0, kOriginX + 640.0f + margin);
            }
            for (auto &v : vertices) {
                v.x = (v.x - kOriginX) * 2.0f - 640.0f;
                v.y = v.y - kOriginY - 224.0f;
            }
            renderer.draw(material, kIdentity, vertices.data(), uint32_t(vertices.size()), it->texture);
        }
        std::erase_if(g_pending, [](const Pending &p) { return p.layer == 0 && p.texture; });
    }

    std::shared_ptr<const bozo::render::Texture> texture(const uint8_t *rdram, const R5900Context *ctx, uint32_t address)
    {
        return lookUp(rdram, ctx, address);
    }

    void queue(int32_t layer, std::shared_ptr<const bozo::render::Texture> texture, std::vector<bozo::render::Vertex> triangles,
               const Clip &clip)
    {
        using bozo::render::Vertex;
        const auto mix = [](const Vertex &a, const Vertex &b, float t) {
            Vertex out = a;
            out.x = a.x + (b.x - a.x) * t;
            out.y = a.y + (b.y - a.y) * t;
            out.u = a.u + (b.u - a.u) * t;
            out.v = a.v + (b.v - a.v) * t;
            out.rgba = 0;
            for (uint32_t k = 0; k < 32; k += 8) {
                const float ca = float((a.rgba >> k) & 0xffu), cb = float((b.rgba >> k) & 0xffu);
                out.rgba |= uint32_t(std::lround(ca + (cb - ca) * t)) << k;
            }
            return out;
        };
        const auto cut = [&](std::vector<Vertex> &polygon, auto inside, auto crossing) {
            std::vector<Vertex> out;
            for (size_t i = 0; i < polygon.size(); ++i) {
                const Vertex &a = polygon[i], &b = polygon[(i + 1) % polygon.size()];
                if (inside(a))
                    out.push_back(a);
                if (inside(a) != inside(b))
                    out.push_back(mix(a, b, crossing(a, b)));
            }
            polygon = std::move(out);
        };
        std::vector<Vertex> kept;
        for (size_t t = 0; t + 2 < triangles.size(); t += 3) {
            std::vector<Vertex> polygon(triangles.begin() + std::ptrdiff_t(t), triangles.begin() + std::ptrdiff_t(t + 3));
            cut(polygon, [&](const Vertex &v) { return v.x >= clip.x0; }, [&](const Vertex &a, const Vertex &b) { return (clip.x0 - a.x) / (b.x - a.x); });
            cut(polygon, [&](const Vertex &v) { return v.x <= clip.x1; }, [&](const Vertex &a, const Vertex &b) { return (clip.x1 - a.x) / (b.x - a.x); });
            cut(polygon, [&](const Vertex &v) { return v.y >= clip.y0; }, [&](const Vertex &a, const Vertex &b) { return (clip.y0 - a.y) / (b.y - a.y); });
            cut(polygon, [&](const Vertex &v) { return v.y <= clip.y1; }, [&](const Vertex &a, const Vertex &b) { return (clip.y1 - a.y) / (b.y - a.y); });
            for (size_t i = 1; i + 1 < polygon.size(); ++i)
                for (const Vertex *v : {&polygon[0], &polygon[i], &polygon[i + 1]}) {
                    kept.push_back(*v);
                    kept.back().x += kOriginX;
                    kept.back().y += kOriginY;
                }
        }
        if (!kept.empty())
            g_pending.push_back({std::move(texture), layer, std::move(kept)});
    }

    void print(const uint8_t *rdram, const R5900Context *ctx, int32_t x, int32_t top, uint32_t text, uint32_t colour)
    {
        printText(rdram, ctx, x, top, text, ~0u, colour);
    }

    float label(const uint8_t *rdram, const R5900Context *ctx, int32_t layer, float x, float top, std::u16string_view text, uint32_t colour, float size)
    {
        std::vector<Pending> drawn;
        size_t i = 0;
        const float width = drawText(rdram, ctx, drawn, gpWord(rdram, ctx, kSmallFont), layer, {-4096.0f, -4096.0f, 4096.0f, 4096.0f}, 0, 0,
                                     [&]() -> uint16_t { return i < text.size() ? text[i++] : 0; }, colour);
        if (colour)
            for (Pending &glyph : drawn) {
                for (auto &v : glyph.vertices)
                    v.x = kOriginX + x + (v.x - kOriginX) * size, v.y = kOriginY + top + (v.y - kOriginY) * size;
                g_pending.push_back(std::move(glyph));
            }
        return width * size;
    }

    void nudge(float x, float y)
    {
        g_nudgeX = x;
        g_nudgeY = y;
    }

    void record(std::vector<Print> *into) { g_record = into; }
    bool recording() { return g_record; }
    uint32_t panels() { return std::exchange(g_panels, 0u); }

    std::shared_ptr<const bozo::render::Texture> icon(Icon which)
    {
        static const auto icons = [] {
            std::vector<std::shared_ptr<const bozo::render::Texture>> out;
            uint64_t key = 0x49434f4e00000000ull;
            for (auto &texture : con::textures::fromDisc(con::world::discImage(), "INVENTRY.LMP",
                                                         {"scale03.tex", "tinyweight.tex", "tinydamage.tex", "tinyblunt.tex", "tinyab.tex"})) {
                if (texture.rgba.empty()) {
                    out.push_back(nullptr);
                    continue;
                }
                if (looksStacked(texture))
                    interleaveFields(texture);
                for (uint32_t &texel : texture.rgba) // dark bronze, for the menus' black: twice as bright on the world
                    for (int shift = 0; shift < 24; shift += 8)
                        texel = (texel & ~(0xffu << shift)) | std::min((texel >> shift & 0xffu) * 2, 0xffu) << shift;
                texture.key = ++key;
                texture.version = 1;
                out.push_back(std::make_shared<bozo::render::Texture>(std::move(texture)));
            }
            return out;
        }();
        return icons[size_t(which)];
    }

    void picture(int32_t layer, const std::shared_ptr<const bozo::render::Texture> &texture, float x0, float y0, float x1, float y1, uint32_t colour)
    {
        if (texture)
            drawQuad(g_pending, texture, layer, wholeScreen(), x0, y0, x1, y1, 0, 0, 1, 1, colour);
    }

    void box(int32_t layer, float x0, float y0, float x1, float y1, uint32_t colour)
    {
        drawQuad(g_pending, nullptr, layer, wholeScreen(), x0, y0, x1, y1, 0, 0, 0, 0, colour);
    }

    namespace
    {
        // The item under the inventory's cursor, and the frame it came under it and was last drawn there.
        uint32_t g_hovered = 0, g_hoverStart = 0, g_hoverLast = 0;

        // Gloves hang an arm's span apart, boots a stride: to a hand's width of each other.
        void bringTogether(con::characters::Still &pair)
        {
            float inner = 1e9f, outer = 0.0f;
            for (const auto &c : pair.corners)
                inner = std::min(inner, std::fabs(c.x)), outer = std::max(outer, std::fabs(c.x));
            const float shift = inner - (outer - inner) * 0.15f;
            for (auto &c : pair.corners)
                c.x -= std::copysign(shift, c.x);
        }

        // The model turning about the screen's vertical, fitted to the picture's rectangle at every angle; back to front, as
        // the 2D list has no depth.
        std::vector<bozo::render::Vertex> turned(const con::characters::Still &model, float x, float y, float width, float height, float angle, bool upsideDown)
        {
            std::array<float, 3> low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
            for (const auto &c : model.corners) {
                const std::array<float, 3> at{c.x, c.y, c.z};
                for (size_t k = 0; k < 3; ++k)
                    low[k] = std::min(low[k], at[k]), high[k] = std::max(high[k], at[k]);
            }
            // Long things lie flat in the world: their longest side goes along the picture's.
            std::array<size_t, 3> axis{0, 1, 2};
            std::sort(axis.begin(), axis.end(), [&](size_t a, size_t b) { return high[a] - low[a] > high[b] - low[b]; });
            const size_t up = height >= width ? axis[0] : axis[1], across = height >= width ? axis[1] : axis[0], deep = axis[2];
            const float sign = (across + 1) % 3 == up ? 1.0f : -1.0f, over = upsideDown ? -1.0f : 1.0f;
            const auto framed = [&](const std::array<float, 3> &v) {
                return model.worn ? std::array<float, 3>{v[0], v[2], -v[1]} : std::array<float, 3>{v[across] * over, v[up] * over, v[deep] * sign};
            };
            const auto middle = framed({(low[0] + high[0]) / 2, (low[1] + high[1]) / 2, (low[2] + high[2]) / 2});
            float reach = 1e-3f, tall = 1e-3f;
            for (const auto &c : model.corners) {
                const auto at = framed({c.x, c.y, c.z});
                reach = std::max(reach, std::hypot(at[0] - middle[0], at[2] - middle[2]));
                tall = std::max(tall, std::fabs(at[1] - middle[1]));
            }
            const float scale = std::min(width / reach, height / tall) / 2.0f, s = std::sin(angle), co = std::cos(angle);
            const auto turn = [&](std::array<float, 3> v) { return std::array<float, 3>{v[0] * co + v[2] * s, -v[1], v[2] * co - v[0] * s}; };
            // Camera space is x right, y down, z towards the viewer: a key light from the upper left, a weak one from the right.
            con::lights::Lights lights;
            lights.direction[0] = {-0.48f, -0.6f, 0.64f};
            lights.colour[0] = {110.0f, 110.0f, 110.0f};
            lights.direction[1] = {0.8f, 0.0f, 0.6f};
            lights.colour[1] = {40.0f, 40.0f, 40.0f};
            lights.ambient = {70.0f, 70.0f, 70.0f};
            const con::lights::Shader shader(lights);
            struct Triangle
            {
                float depth;
                std::array<bozo::render::Vertex, 3> corners;
            };
            std::vector<Triangle> triangles;
            for (size_t i = 0; i + 2 < model.corners.size(); i += 3) {
                Triangle t{};
                for (size_t k = 0; k < 3; ++k) {
                    auto &v = t.corners[k] = model.corners[i + k];
                    auto at = framed({v.x, v.y, v.z});
                    for (size_t j = 0; j < 3; ++j)
                        at[j] = (at[j] - middle[j]) * scale;
                    at = turn(at);
                    v.x = x + width / 2 + at[0];
                    v.y = y + height / 2 + at[1];
                    v.z = 0.0f;
                    v.rgba = shader(con::simd::load3(turn(framed(model.normals[i + k]))));
                    t.depth += at[2];
                }
                triangles.push_back(t);
            }
            std::stable_sort(triangles.begin(), triangles.end(), [](const Triangle &a, const Triangle &b) { return a.depth < b.depth; });
            std::vector<bozo::render::Vertex> out;
            for (const Triangle &t : triangles)
                out.insert(out.end(), t.corners.begin(), t.corners.end());
            return out;
        }

        // getPicName(name, class, item), without the extension. The name lies on the guest's stack, above the call's own.
        std::string partName(uint8_t *rdram, R5900Context *ctx, Runtime *rt, uint32_t kind, uint32_t item)
        {
            R5900Context own = *ctx; // on the thread's own, a pause inside would go on with these registers
            const uint32_t sp = getRegU32(ctx, 29), name = sp - 0x100u;
            setRegU64(&own, 4, name);
            setRegU64(&own, 5, kind);
            setRegU64(&own, 6, item);
            setRegU64(&own, 29, sp - 0x200u);
            getPicName__4itemPciPQ24item11description_0x1075f0(rdram, &own, rt);
            const char *text = reinterpret_cast<const char *>(rdram + (name & 0x1ffffffu));
            const std::string full(text, strnlen(text, 0x100));
            return full.substr(0, full.rfind('.'));
        }

        // shopDrawItemBitmap calls this for the item under the cursor alone, right after its picture: its model takes the
        // picture's place, turning. An item without a model keeps picture and glow.
        void itemGlow(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t item = guest<uint32_t>(rdram, getRegU32(ctx, 29) + 0x50u), record = item ? guest<uint32_t>(rdram, item) : 0;
            const auto picture = lookUp(rdram, ctx, getRegU32(ctx, 4));
            con::characters::Still model;
            bool upsideDown = false;
            bool drawn = record && picture && !g_pending.empty() && g_pending.back().texture == picture;
            if (drawn) {
                const uint32_t player = guest<uint32_t>(rdram, getRegU32(ctx, 29) + 0x54u);
                const std::string name = partName(rdram, ctx, rt, guest<uint32_t>(rdram, kPlayerClass + player * 0x5db0u), item);
                drawn = !name.starts_with("choker"); // their models are see-through but for the stones
                if (drawn)
                    model = con::characters::equipment(name);
                upsideDown = name == "potionexplode" || name == "potionfire" || name == "potiongas"; // held by the neck, to be thrown
                if (model.worn && (name.find("glove") != std::string::npos || name.find("boots") != std::string::npos))
                    bringTogether(model);
            }
            if (drawn && model.corners.empty()) {
                // getProxyMeshId
                uint32_t mesh = uint32_t(int32_t(guest<int16_t>(rdram, record + 0x34)));
                const uint64_t variant = guest<uint64_t>(rdram, item + 8);
                if (variant & (0x8000ull << 21))
                    mesh += uint32_t(variant >> 11) & 0x1fu;
                if (mesh < kItemMeshCount) {
                    const auto resource = [&](uint32_t name) {
                        const uint32_t at = guest<uint32_t>(rdram, kItemMeshes + mesh * 16u + name);
                        return con::textures::findResource(rdram, getRegU32(ctx, 28), kItemLump, reinterpret_cast<const char *>(rdram + (at & 0x1ffffffu)));
                    };
                    const uint32_t vif = resource(0), tex = resource(4);
                    if (vif && tex)
                        model = con::characters::still(rdram, vif, tex);
                }
            }
            if (model.corners.empty()) {
                shopDrawItemBitmapGlow__FP8_textureii_0x1bc488(rdram, ctx, rt);
                return;
            }
            const uint32_t frame = gpWord(rdram, ctx, kFrame);
            if (item != g_hovered || frame - g_hoverLast > 2u)
                g_hoverStart = frame;
            g_hovered = item;
            g_hoverLast = frame;
            // One turn in three seconds.
            const float angle = float((frame - g_hoverStart) % 180u) * (6.2831853f / 180.0f);
            const int32_t layer = g_pending.back().layer;
            g_pending.pop_back();
            Clip clip;
            clip.y0 = 102.0f;
            queue(layer, model.texture, turned(model, float(int32_t(getRegU32(ctx, 5))), float(int32_t(getRegU32(ctx, 6))),
                                               float(picture->width), float(picture->height), angle, upsideDown), clip);
            ctx->pc = getRegU32(ctx, 31);
        }
    }

    void install(bozo::port::Registry &runtime)
    {
        runtime.registerFunction(kItemGlow, &itemGlow);
        runtime.registerFunction(kTextureDrawColor, &textureDrawColor);
        runtime.registerFunction(kRunHud, &runHud);
        runtime.registerFunction(kFontPrint, &fontPrint);
        runtime.registerFunction(kFontPrintCentered, &fontPrintCentered);
        runtime.registerFunction(kFontScissor, &fontScissor);
        runtime.registerFunction(kFontEnd, &fontEnd);
        runtime.registerFunction(kTextureDrawSuperColor, &textureDrawSuperColor);
        runtime.registerFunction(kTextureDrawFloat, &textureDrawFloat);
        runtime.registerFunction(kRectangleDraw, &rectangleDraw);
    }

    void stateLoaded()
    {
        g_pending.clear();
        g_fontPending.clear();
        g_textures.clear();
        g_picture = 0;
        g_pictureHeld = false;
    }
}
