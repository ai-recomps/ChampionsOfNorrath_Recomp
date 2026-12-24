#pragma once

#include "bozo/context.h"
#include "bozo/port.h"

#include <algorithm>
#include <cstdint>

namespace con::feet
{
    // The game steps up at most this far; no more than that is a step down either. A deeper drop is a fall.
    constexpr float kStep = 12.0f;
    // Floor further below than this is not under the feet: a slope of 45 degrees reaches 20.
    constexpr float kReach = 22.0f;

    // Whether someone who began to fall a frame ago only walked down a step. `fall` is what one frame of falling makes of
    // the upward speed 0, `stand` the height the game would stand them at.
    constexpr bool steppedDown(float z, float speed, float fall, float stand)
    {
        return speed == -fall && stand < z && z - stand <= kStep;
    }

    // The height to draw someone at: on `floor`, the mean floor under the feet. High in the air they stay at `z`, and so does
    // someone at rest above the floor, who stands on an object.
    constexpr float drawnAt(float z, float speed, float stand, float floor)
    {
        const float air = std::max(z - stand, 0.0f); // the next step up can be in reach already
        if (air > 0.5f && speed == 0.0f)
            return z;
        return z + (floor - z) * std::clamp((2.0f * kStep - air) / kStep, 0.0f, 1.0f);
    }

    // The height this player is drawn at now, for a camera to follow.
    float drawnHeight(uint8_t *rdram, const R5900Context *ctx, Runtime *rt, uint32_t player);
}
