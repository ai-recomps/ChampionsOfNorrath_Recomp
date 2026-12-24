#pragma once

#include "bozo/port.h"

#include <cstdint>
#include <string>

// A beam of light over every item on the ground, in the colour of its rarity, and a box with the stats of the one a player is near.
namespace con::loot
{
    bool beams();
    void setBeams(bool on);
    void setConfigDir(const std::string &dir); // reads loot.ini there; setBeams writes it
    void frame(uint8_t *rdram, R5900Context *ctx, Runtime *rt); // finds the items, before the world and the 2D are drawn
    uint32_t offered(uint32_t player); // the colour for the name of the item this player can pick up, 0 the game's own
    void submit();
    void clear();
}
