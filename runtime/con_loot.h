#pragma once

#include "bozo/port.h"

#include <cstdint>
#include <string>

// A beam of light over every item on the ground, in the colour of its rarity.
namespace con::loot
{
    bool beams();
    void setBeams(bool on);
    void setConfigDir(const std::string &dir); // reads loot.ini there; setBeams writes it
    void frame(const uint8_t *rdram);          // finds the items, before the world is drawn
    void submit();
    void clear();
}
