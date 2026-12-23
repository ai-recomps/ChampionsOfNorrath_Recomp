// Seats: hotplug fills the first seat without a pad and never shifts anyone; alone, the pad pressed is player 1; a guitar
// gets no seat until it presses; "Assign controllers" takes presses in turn,
// refuses a device twice, and ends early with the unclaimed pads filling the empty seats (or changes nothing).
#include "con_seats.h"

#include <SDL3/SDL.h>

#include <cstdio>

namespace
{
    int failures = 0;

    void check(bool ok, const char *what)
    {
        if (!ok) {
            std::printf("FAILED: %s\n", what);
            ++failures;
        }
    }

    SDL_Event event(SDL_EventType type)
    {
        SDL_Event e{};
        e.type = type;
        e.common.timestamp = SDL_GetTicksNS();
        return e;
    }

    void plug(uint32_t id, bool in)
    {
        SDL_Event e = event(in ? SDL_EVENT_GAMEPAD_ADDED : SDL_EVENT_GAMEPAD_REMOVED);
        e.gdevice.which = id;
        con::seats::handle(e);
    }

    void press(uint32_t id, SDL_GamepadButton button)
    {
        SDL_Event e = event(SDL_EVENT_GAMEPAD_BUTTON_DOWN);
        e.gbutton.which = id, e.gbutton.button = button;
        con::seats::handle(e);
    }

    void key(SDL_Scancode code)
    {
        SDL_Event e = event(SDL_EVENT_KEY_DOWN);
        e.key.scancode = code, e.key.down = true;
        con::seats::handle(e);
    }

    bool seats(uint32_t a, uint32_t b, uint32_t c, uint32_t d, int keyboard)
    {
        const uint32_t pads[] = {a, b, c, d};
        for (int i = 0; i < con::seats::kSeats; ++i)
            if (con::seats::seat(i).pad != pads[i] || con::seats::seat(i).keyboard != (i == keyboard))
                return false;
        return true;
    }
}

int main()
{
    using namespace con::seats;
    check(seats(0, 0, 0, 0, 0), "the keyboard alone is player 1");
    plug(7, true), plug(9, true), plug(11, true);
    check(seats(7, 9, 11, 0, 0), "pads in the order plugged in, the first with the keyboard");
    plug(9, false);
    check(seats(7, 0, 11, 0, 0), "a pad pulled out leaves its seat empty, nobody shifts");
    plug(13, true);
    check(seats(7, 13, 11, 0, 0), "a new pad takes the first seat without one");

    press(11, SDL_GAMEPAD_BUTTON_START);
    check(seats(11, 13, 7, 0, 0), "a pad pressed in the menus changes places with player 1's");
    press(7, SDL_GAMEPAD_BUTTON_START);
    check(seats(7, 13, 11, 0, 0), "so does the next one: a stray press settles nothing");
    static Stage stage;
    setStage([] { return stage; });
    stage = Stage::Party;
    press(11, SDL_GAMEPAD_BUTTON_START);
    check(seats(7, 13, 11, 0, 0), "in a party nobody moves");
    stage = Stage::Alone;
    press(11, SDL_GAMEPAD_BUTTON_START);
    check(seats(11, 13, 7, 0, 0), "playing alone, the first pad pressed is player 1's");
    press(7, SDL_GAMEPAD_BUTTON_START);
    check(seats(11, 13, 7, 0, 0), "and stays so");
    stage = Stage::Menus;

    beginAssign();
    check(prompt(false) == "Player 1: press Cross or Enter  (Circle / Esc: done)", "the first prompt");
    key(SDL_SCANCODE_RETURN);
    press(11, SDL_GAMEPAD_BUTTON_SOUTH);
    key(SDL_SCANCODE_RETURN); // the keyboard is taken
    check(prompt(true).find("taken") != std::string::npos && prompt(true).find("Player 3") == 0, "a device is not taken twice");
    press(11, SDL_GAMEPAD_BUTTON_SOUTH);
    check(prompt(true).find("Player 3") == 0, "still player 3's turn");
    press(7, SDL_GAMEPAD_BUTTON_SOUTH);
    press(7, SDL_GAMEPAD_BUTTON_EAST); // B: done after three players
    check(prompt(true).empty(), "done");
    check(seats(0, 11, 7, 13, 0), "keyboard player 1, the pads as chosen, the unclaimed pad in the empty seat");

    beginAssign();
    key(SDL_SCANCODE_ESCAPE); // nothing chosen: nothing changes
    check(prompt(true).empty() && seats(0, 11, 7, 13, 0), "Escape at the first prompt keeps the seats");

    beginAssign();
    press(13, SDL_GAMEPAD_BUTTON_SOUTH);
    press(7, SDL_GAMEPAD_BUTTON_SOUTH);
    press(11, SDL_GAMEPAD_BUTTON_SOUTH);
    key(SDL_SCANCODE_KP_ENTER); // the fourth: the keyboard, which ends it
    check(prompt(true).empty() && seats(13, 7, 11, 0, 3), "four players chosen: the keyboard may be any seat");

    press(7, SDL_GAMEPAD_BUTTON_START);
    check(seats(13, 7, 11, 0, 3), "assigned seats stay, in the menus too");

    // A guitar, as SDL sees it (a virtual device: only its name matters here).
    SDL_Init(SDL_INIT_GAMEPAD);
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD, desc.naxes = SDL_GAMEPAD_AXIS_COUNT, desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "GuitarHero for Playstation (R) 3";
    const SDL_JoystickID guitar = SDL_AttachVirtualJoystick(&desc);
    check(guitar != 0, "a virtual guitar");
    plug(guitar, true);
    check(seats(13, 7, 11, 0, 3), "a guitar takes no free seat");
    SDL_Quit();

    if (failures == 0)
        std::printf("con-seats-tests: ok\n");
    return failures ? 1 : 0;
}
