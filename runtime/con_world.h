#pragma once

#include "bozo/port.h"
#include "bozo/render/texture.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace con::world
{
    void setDiscImage(const std::string &path);
    const std::string &discImage();
    void drawChunk(const uint8_t *rdram, const R5900Context *ctx);
    void drawModel(const uint8_t *rdram, const R5900Context *ctx);
    void drawWater(const uint8_t *rdram, const R5900Context *ctx);
    // Builds the frame's 3D, empty on a 2D-only frame; con_graphics.cpp publishes it, with the 2D.
    void endFrame(uint32_t clearColour);
    // Whether the frame just ended drew 3D.
    bool published();
    // The camera of the picture now shown, any thread. A pixel's distance is depthOffset / (z - depthScale), z its GS depth
    // (0 to 4096, near is high); at that distance the picture is 2 x halfWidth x distance wide.
    struct Light // in view space (right, up, ahead), its strength against the unlit world's
    {
        std::array<float, 3> at{};
        float reach2 = 0.0f, falloff = 0.0f, strength = 0.0f; // the game's: (reach2 - distance^2) x falloff, 0 to 1
    };
    struct Eye
    {
        bool world = false; // the game's world, not a menu, a movie or the inventory's figure
        float depthScale = 0.0f, depthOffset = 0.0f, halfWidth = 0.0f, halfHeight = 0.0f; // 0: not known
        std::array<float, 3> up{}; // the world's, in view space
        std::array<Light, 4> lights{}; // the nearest to what the camera looks at, strength 0: none
    };
    Eye eye();
    // How much of the way along `delta` is free of solid level geometry and scenery, as drawn so far in this level. Much of it
    // the game's own collision does not have (arches, wall tops, stairwells).
    // shortcut: scenery the game takes away stays solid here until the level changes, drop its mesh if that ever shows.
    float clear(const std::array<float, 3> &from, const std::array<float, 3> &delta);
    std::shared_ptr<const bozo::render::Texture> environment(const uint8_t *rdram, uint32_t gp);
    void stateLoaded();
}
