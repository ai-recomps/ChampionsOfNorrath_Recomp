#pragma once

#include "bozo/port.h"
#include "bozo/render/renderer.h"

#include <cstdint>
#include <memory>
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
    float label(const uint8_t *rdram, const R5900Context *ctx, int32_t layer, float x, int32_t top, std::u16string_view text, uint32_t colour);
    // A plain rectangle in the 2D list.
    void box(int32_t layer, float x0, float y0, float x1, float y1, uint32_t colour);
}
