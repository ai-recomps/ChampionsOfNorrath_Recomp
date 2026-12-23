#pragma once

#include <cstdint>

namespace con::water
{
    void step(uint8_t *rdram, uint32_t heights, uint32_t velocities, uint32_t mask);
    // A tile that comes into view starts still, its edges sloping to the tiles beside it: `beside` are those before and after it
    // by column, then by row (0: none), `slope` the weight of one cell of distance.
    void smooth(uint8_t *rdram, uint32_t tile, const uint32_t (&beside)[4], float slope);
}
