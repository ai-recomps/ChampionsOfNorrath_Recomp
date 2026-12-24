// Widescreen: the game's frustum widened to the chosen shape (16:9 at first) and every native layer drawn on a screen that much wider.
#pragma once

#include "bozo/port.h"
#include "bozo/state.h"

#include <array>
#include <functional>
#include <string>

namespace con::widescreen
{
    struct Aspect
    {
        const char *name;
        float ratio;
    };
    constexpr std::array<Aspect, 4> kAspects = {{{"16:9", 16.0f / 9.0f}, {"16:10", 1.6f}, {"21:9", 43.0f / 18.0f}, {"32:9", 32.0f / 9.0f}}}; // 21:9 as on a 3440x1440 screen

    // Called with the picture's aspect whenever it changes.
    void setAspectSink(std::function<void(float aspect)> sink);

    // The one shown, by its place in kAspects.
    int choice();
    void setChoice(int index);
    void setConfigDir(const std::string &dir); // reads aspect.ini there; setChoice writes it

    // The screen's width over the 4:3 one's: 4/3 at 16:9.
    float extent();

    void state(bozo::state::Archive &a);
    void frame(uint8_t *rdram, R5900Context *ctx, Runtime *rt);
    void install(bozo::port::Registry &runtime);
}
