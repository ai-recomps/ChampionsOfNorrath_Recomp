#pragma once

#include <array>
#include <cstdint>
#include <string>

// What online play (con_net.cpp) needs of the character selection.
namespace con::race_class
{
    // A finished character as peers send it: the game's selection entry (name 32, character, hair, colour, skin, beard,
    // four stats), then the class chosen (-1: the character's own).
    using Choice = std::array<uint8_t, 42>;

    void beginAlone(uint8_t *rdram);                                     // the selection level will make one player, the first
    Choice choice(uint8_t *rdram);                                       // what the first player made
    void choose(uint8_t *rdram, uint32_t slot, const Choice &choice);    // from the network: checked, then the slot's
    void enforce(uint8_t *rdram);                                        // the next level makes every player from their slot
    std::string describe(const Choice &choice);                          // "Name, High Elf Ranger"
}
