#pragma once

#include <cstdint>

namespace con::parry
{
    // The game keeps a clock for each player that nothing else reads: half a second once rested, running down in state 8
    // (blocking), 0 on letting go. Up again it takes a quarter of a second to count as rested, so mashing Block parries nothing.
    constexpr float kRested = 0.5f, kWindow = 0.25f;
    constexpr int32_t kBlocking = 8;
    constexpr bool inTime(int32_t state, float clock) { return state == kBlocking && clock > kRested - kWindow; }

    // The kinds of a hit: slash, pierce and bludgeon are a blade's or a claw's, with 2 an arrow's; spells have none of them.
    constexpr bool melee(uint32_t kinds) { return (kinds & 0xdu) != 0 && (kinds & 2u) == 0; }
}
