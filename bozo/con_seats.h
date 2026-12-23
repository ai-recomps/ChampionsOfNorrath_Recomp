// Local co-op seats: which device plays which of the four players. A seat is one gamepad (by SDL instance id) and / or the
// keyboard (on exactly one seat). Pads are the game's pad input (bozo/libs/pad.h) read through input.ini's bindings
// (bozo/app/input_bindings.h); BozoEngine's own DevicePad is not used for the game, only for the window's own actions.
//
// Default: the keyboard on player 1, a new gamepad on the first seat without one (so pads in the order they were
// plugged in, the first sharing player 1 with the keyboard, as before). Guitars and drum kits get none. With one player, a
// pad that presses a button changes places with player 1's: always in the menus, and while playing until player 1's own pad
// has pressed one. A pad pulled out frees its seat, nobody else moves. "Assign controllers" (beginAssign) asks each player in
// turn to press A / Cross or Enter, and its answer stays. input.ini's `gamepad =` is not read any more: the seats decide.
#pragma once

#include "bozo/libs/pad.h"

#include <cstdint>
#include <string>

union SDL_Event;

namespace con::seats
{
    constexpr int kSeats = 4;

    struct Seat
    {
        uint32_t pad = 0;      // an SDL_JoystickID, 0: none
        bool keyboard = false;
    };

    // The window's SDL event watch: gamepads plugged and pulled, keys, mouse buttons, and the assignment's presses.
    void handle(const SDL_Event &event);
    // The game's pad input; the keyboard and gamepads reach the game only while the window has the focus.
    bozo::libs::PadInput &input();
    // Starts "Assign controllers": the next presses are the players', in turn (any thread).
    void beginAssign();
    // What to ask while assigning ("Player 2: press A or Enter"), "" when not (any thread).
    std::string prompt(bool xbox);
    Seat seat(int n);
    // While typing() (the name screen), letter, digit, Space, Backspace and Enter keys pressed then press no pad buttons
    // until released. Set once, before the window opens.
    void setTyping(bool (*typing)());
    // Where the game is: the menus or one player's selection screens, one player playing, two or more. Set likewise.
    enum class Stage { Menus, Alone, Party };
    void setStage(Stage (*stage)());
}
