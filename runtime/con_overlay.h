#pragma once

#include "bozo/port.h"
#include "bozo/render/renderer.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace con::overlay
{
    // Screen pixels of the 640x448 2D screen, as the game's 2D calls give them.
    struct Clip
    {
        float x0 = 0.0f, y0 = 0.0f, x1 = 640.0f, y1 = 448.0f;
    };

    void install(bozo::port::Registry &runtime);
    void endFrame(const uint8_t *rdram, const R5900Context *ctx);
    // A game texture (its in-memory lump) decoded for the renderer, cached by its contents.
    std::shared_ptr<const bozo::render::Texture> texture(const uint8_t *rdram, const R5900Context *ctx, uint32_t address);
    // Triangles in screen pixels, drawn in the 2D list's layer order, clipped to the rectangle.
    void queue(int32_t layer, std::shared_ptr<const bozo::render::Texture> texture, std::vector<bozo::render::Vertex> triangles,
               const Clip &clip);
    void stateLoaded();
    // A UI model's frame (the inventory's player): the frame's layer-0 2D, its backdrop, drawn now into the 3D frame
    // under the model, as the game's lists do, instead of over it with the rest of the 2D.
    // Its pictures at the 4:3 edges are carried on into the widescreen margins.
    void drawBackdrop();
    // A guest UTF-16 text in the current font and layer (as fontPrint draws it, between fontStart and fontEnd), any colour.
    void print(const uint8_t *rdram, const R5900Context *ctx, int32_t x, int32_t top, uint32_t text, uint32_t colour);
    // Our own text in the game's small font, any time in the frame; its width in pixels (colour 0 only measures).
    float label(const uint8_t *rdram, const R5900Context *ctx, int32_t layer, float x, float top, std::u16string_view text, uint32_t colour,
                float size = 1.0f);
    // Moves the next game icon or text by this part of a pixel.
    void nudge(float x, float y);
    // One text the game prints. While `into` is set its 2D calls draw nothing and their texts go there.
    struct Print
    {
        int32_t x, top;
        std::u16string text;
        uint32_t colour;
    };
    void record(std::vector<Print> *into);
    bool recording();
    // The players whose panel was drawn since the last call, a bit each: none while a menu, talk or scene hides it.
    uint32_t panels();
    // One of the menus' small pictures, from the disc: the game keeps them only while a menu is open. Null if there is none.
    // `colour`: 0x80 leaves the picture as it is, more is brighter; these are drawn for the menus and dark on the world.
    enum class Icon { Scales, Weight, Damage, Blunt, Armor };
    std::shared_ptr<const bozo::render::Texture> icon(Icon which);
    void picture(int32_t layer, const std::shared_ptr<const bozo::render::Texture> &texture, float x0, float y0, float x1, float y1,
                 uint32_t colour = 0x80ffffffu);
    // A plain rectangle in the 2D list.
    void box(int32_t layer, float x0, float y0, float x1, float y1, uint32_t colour);
}
