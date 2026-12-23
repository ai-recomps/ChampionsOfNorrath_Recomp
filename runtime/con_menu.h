#pragma once
// CoN's Options menu sorted into pages (Audio, Controls, Display, Gameplay, Online), with the window's video settings on the
// Display page, Quit to Desktop on the main menu, and the game's memory card texts reworded for local saves. con_menu.cpp says how.

#include "bozo/port.h"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace con::menu
{
    // The 3D picture's look (bozo/con_picture.cpp), in percent; 100 and no glow leave it as the game drew it.
    struct Picture
    {
        int contrast = 110, saturation = 115, gamma = 110;
        int glow = 2, shading = 2, relief = 1, sharpness = 1; // 0 off, 1 low, 2 medium, 3 high
        bool operator==(const Picture &) const = default;
    };
    // The window's video settings as the Display page shows and changes them.
    struct Video
    {
        int width = 0, height = 0;
        int mode = 0;             // 0 windowed, 1 fullscreen, 2 borderless
        float renderScale = 1.0f; // the 3D's resolution against the window's
        std::vector<std::pair<int, int>> sizes; // the window sizes to offer
        int antiAliasing = 0;     // samples: 0, 2, 4, 8
        int textureSmoothing = 0; // 0 off, 1 trilinear, 2 to 16 anisotropic
        int textureDetail = 1;    // the world's textures drawn from copies this many times as large: 1, 2, 4
        Picture picture;
    };

    // Any thread: the window's settings now, and a change to apply and save. Without them (headless) the page
    // shows and changes a copy only.
    void setVideo(std::function<Video()> get, std::function<void(const Video &)> set);
    // Any thread: closes the program (the main menu's Quit to Desktop; unset, headless: the row does nothing).
    void setQuit(std::function<void()> quit);

    // Any thread: the Controls page's "Assign Controllers" row starts the window's controller assignment, and while that asks
    // players to press a button (its prompt is not empty) the row shows the prompt and the menu ignores the pads. Unset
    // (headless): the row does nothing.
    void setAssign(std::function<void()> begin, std::function<std::string()> prompt);

    // Any thread: a key typed on the keyboard (a letter, a digit, "." "-" ":", 8 for backspace) while the Online page
    // edits the room code or the relay address; dropped when it is not.
    void typed(char key);

    // The menu's native instruction sites (con_graphics.cpp's handler asks first): false, the instruction still runs.
    bool instruction(uint8_t *rdram, R5900Context *ctx, uint32_t pc);
    void install(bozo::port::Registry &runtime);
}
