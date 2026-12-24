#pragma once

#include "bozo/port.h"

#include "bozo/render/renderer.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace con::characters
{
    void draw(const uint8_t *rdram, const R5900Context *ctx);
    void drawAttachment(const uint8_t *rdram, const R5900Context *ctx);
    void drawEffect(const uint8_t *rdram, const R5900Context *ctx);
    void submit(bool background);
    size_t pending();

    // A model at rest, unlit: its triangles in model units with a unit normal per corner, and its texture as models draw it.
    struct Still
    {
        std::vector<bozo::render::Vertex> corners;
        std::vector<std::array<float, 3>> normals;
        std::shared_ptr<const bozo::render::Texture> texture;
        bool worn = false; // a part of a body: x to its left, z up, its front towards -y
    };
    // The meshes the game shows by default (no texture or no triangles: nothing to draw).
    Still still(const uint8_t *rdram, uint32_t vif, uint32_t tex);
    // The part a character holds or wears, by getPicName's name without its extension, read from the disc (empty: no such part).
    const Still &equipment(const std::string &name);
    void clear();
    void stateLoaded();
}
