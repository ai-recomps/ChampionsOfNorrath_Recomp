// CoN's memory card queue against BozoEngine's card: its file numbers handed out as a PS2's are.
#pragma once

#include "bozo/libs/libraries.h"
#include "bozo/port.h"

#include <cstdint>
#include <string>
#include <vector>

namespace con::saves
{
    void attach(bozo::libs::Libraries &libraries);
    // The save header's native instruction site (con_graphics.cpp's handler asks): false, the instruction still runs.
    bool instruction(uint8_t *rdram, R5900Context *ctx, uint32_t pc);
    // The characters in the card's saves, for online play. `id` finds one again (empty in net.ini: a new character).
    struct Character
    {
        std::string id;                // "<save>.<player>"
        std::string name;              // as the Online page shows it
    };
    std::vector<Character> characters();
    std::vector<uint8_t> character(const std::string &id); // their save with them alone in it (con_save_image.h); empty: gone

    void install(bozo::port::Registry &runtime);
}
