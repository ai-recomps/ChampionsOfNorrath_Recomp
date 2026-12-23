// CoN's memory card queue against BozoEngine's card: its file numbers handed out as a PS2's are.
#pragma once

#include "bozo/libs/libraries.h"
#include "bozo/port.h"

namespace con::saves
{
    void attach(bozo::libs::Libraries &libraries);
    // The save header's native instruction site (con_graphics.cpp's handler asks): false, the instruction still runs.
    bool instruction(uint8_t *rdram, R5900Context *ctx, uint32_t pc);
    void install(bozo::port::Registry &runtime);
}
