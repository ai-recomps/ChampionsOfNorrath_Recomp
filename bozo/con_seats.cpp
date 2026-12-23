#include "con_seats.h"

#include "bozo/app/input_bindings.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>
#include <vector>

namespace con::seats
{
    namespace
    {
        // g_mutex guards the seats and is held across SDL calls that take SDL's joystick lock, which the window's thread holds
        // while it runs the event watch: the watch therefore only queues (g_queueMutex), and the game thread applies.
        std::mutex g_mutex, g_queueMutex;
        std::vector<SDL_Event> g_queue;
        Seat g_seat[kSeats] = {{0, true}};
        std::map<uint32_t, SDL_Gamepad *> g_pads; // the gamepads plugged in, by id (opened when first read)
        std::set<uint32_t> g_pressed; // the gamepads that pressed a button, for the log
        bool g_keys[SDL_SCANCODE_COUNT];
        bool g_swallowed[SDL_SCANCODE_COUNT]; // typing keys pressed while typing: no pad buttons until released
        bool (*g_typing)() = nullptr;
        Stage (*g_stage)() = nullptr;

        bool typingKey(SDL_Scancode k)
        {
            return (k >= SDL_SCANCODE_A && k <= SDL_SCANCODE_0) || k == SDL_SCANCODE_SPACE || k == SDL_SCANCODE_BACKSPACE ||
                   k == SDL_SCANCODE_RETURN || k == SDL_SCANCODE_KP_ENTER;
        }
        uint32_t g_mouse = 0; // SDL_MouseButtonFlags

        bool g_assigning = false, g_taken = false;
        bool g_assigned = false; // "Assign controllers" gave out the seats: presses move nobody
        bool g_settled = false;  // player 1's pad was pressed while playing: it stays player 1's until the menus
        int g_next = 0; // the seat asked for
        Seat g_pending[kSeats];
        uint64_t g_since = 0; // SDL_GetTicksNS at the start: presses before it (the one that chose the entry) are not answers

        uint32_t g_rumble[kSeats]{};
        uint64_t g_rumbleAt[kSeats]{};

        int seatOfPad(uint32_t id)
        {
            for (int i = 0; i < kSeats; ++i)
                if (g_seat[i].pad == id)
                    return i;
            return -1;
        }

        // A plugged pad takes the first seat without a pad (`emptyOnly`: the first with nothing at all).
        void place(uint32_t id, bool emptyOnly)
        {
            for (Seat &s : g_seat)
                if (!s.pad && !(emptyOnly && s.keyboard)) {
                    s.pad = id;
                    return;
                }
        }

        const char *nameOf(uint32_t id)
        {
            const char *name = SDL_GetGamepadNameForID(id);
            return name ? name : "?";
        }

        // A guitar or drum kit is a gamepad to SDL, but few play this with one: it gets a seat only when it presses a button or
        // is claimed (adapters and copies of other pads pass for one). By name too: SDL knows a PlayStation one's type only
        // once it is open.
        bool instrument(uint32_t id)
        {
            const SDL_JoystickType type = SDL_GetJoystickTypeForID(id);
            return type == SDL_JOYSTICK_TYPE_GUITAR || type == SDL_JOYSTICK_TYPE_DRUM_KIT || SDL_strcasestr(nameOf(id), "guitar") ||
                   SDL_strcasestr(nameOf(id), "drum");
        }

        SDL_Gamepad *gamepad(uint32_t id)
        {
            SDL_Gamepad *&g = g_pads[id];
            return g ? g : (g = SDL_OpenGamepad(id));
        }

        void finish()
        {
            g_assigning = false;
            if (!g_next)
                return; // nobody chose: the seats stay as they were
            g_assigned = true;
            std::copy(std::begin(g_pending), std::end(g_pending), g_seat);
            for (const auto &[id, g] : g_pads) // pads nobody claimed fill the empty seats, in the order plugged in
                if (seatOfPad(id) < 0 && !instrument(id))
                    place(id, true);
        }

        void claim(uint32_t pad, bool keyboard)
        {
            for (int i = 0; i < g_next; ++i)
                if (keyboard ? g_pending[i].keyboard : g_pending[i].pad == pad) {
                    g_taken = true; // that device is another player's
                    return;
                }
            g_pending[g_next++] = {pad, keyboard};
            g_taken = false;
            if (g_next == kSeats)
                finish();
        }

        // Playing alone, whoever presses is player 1: Windows may list a pad nobody holds first, or one may send a stray press.
        void takeOver(uint32_t id)
        {
            const Stage stage = g_stage ? g_stage() : Stage::Menus;
            if (stage == Stage::Menus)
                g_settled = false;
            if (g_assigned || g_settled || stage == Stage::Party)
                return;
            g_settled = stage == Stage::Alone;
            const uint32_t was = g_seat[0].pad;
            if (was == id)
                return;
            const int i = seatOfPad(id);
            g_seat[0].pad = id;
            if (i >= 0)
                g_seat[i].pad = was;
            else if (was)
                place(was, false); // a guitar had no seat to give back
            std::fprintf(stderr, "[pad] %s pressed a button: player 1\n", nameOf(id));
        }

        void merge(bozo::libs::PadInputState &a, const bozo::libs::PadInputState &b)
        {
            a.buttons |= b.buttons;
            auto stick = [](uint8_t &to, uint8_t from) { to = from != 0x80 ? from : to; };
            stick(a.lx, b.lx), stick(a.ly, b.ly), stick(a.rx, b.rx), stick(a.ry, b.ry);
            for (size_t i = 0; i < a.pressure.size(); ++i)
                a.pressure[i] = std::max(a.pressure[i], b.pressure[i]);
        }

        void apply(const SDL_Event &e) // g_mutex held
        {
            const bool answer = g_assigning && e.common.timestamp >= g_since;
            switch (e.type) {
            case SDL_EVENT_GAMEPAD_ADDED:
                if (!g_pads.emplace(e.gdevice.which, nullptr).second)
                    break;
                if (!instrument(e.gdevice.which))
                    place(e.gdevice.which, false);
                std::fprintf(stderr, "[pad] %s (%04x:%04x, type %s): player %d%s\n", nameOf(e.gdevice.which),
                             SDL_GetGamepadVendorForID(e.gdevice.which), SDL_GetGamepadProductForID(e.gdevice.which),
                             SDL_GetGamepadStringForType(SDL_GetGamepadTypeForID(e.gdevice.which)), seatOfPad(e.gdevice.which) + 1,
                             seatOfPad(e.gdevice.which) < 0 ? " (none until it presses a button)" : "");
                break;
            case SDL_EVENT_GAMEPAD_REMOVED: {
                const auto at = g_pads.find(e.gdevice.which);
                if (at == g_pads.end())
                    break;
                if (at->second)
                    SDL_CloseGamepad(at->second);
                g_pads.erase(at);
                for (Seat &s : g_seat)
                    if (s.pad == e.gdevice.which) {
                        s.pad = 0;
                        if (&s == g_seat)
                            g_settled = false;
                    }
                for (Seat &s : g_pending)
                    if (s.pad == e.gdevice.which)
                        s.pad = 0;
                break;
            }
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP:
                if (e.key.scancode < SDL_SCANCODE_COUNT) {
                    g_keys[e.key.scancode] = e.key.down;
                    if (!e.key.down)
                        g_swallowed[e.key.scancode] = false;
                    else if (g_typing && typingKey(e.key.scancode) && g_typing())
                        g_swallowed[e.key.scancode] = true;
                }
                if (answer && e.key.down && !e.key.repeat) {
                    if (e.key.scancode == SDL_SCANCODE_RETURN || e.key.scancode == SDL_SCANCODE_KP_ENTER)
                        claim(0, true);
                    else if (e.key.scancode == SDL_SCANCODE_ESCAPE)
                        finish();
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP:
                g_mouse = e.button.down ? g_mouse | SDL_BUTTON_MASK(e.button.button) : g_mouse & ~SDL_BUTTON_MASK(e.button.button);
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                if (answer && e.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH)
                    claim(e.gbutton.which, false);
                else if (answer && e.gbutton.button == SDL_GAMEPAD_BUTTON_EAST)
                    finish();
                else if (!g_assigning && g_pads.count(e.gbutton.which)) {
                    if (g_pressed.insert(e.gbutton.which).second)
                        std::fprintf(stderr, "[pad] first press from %s\n", nameOf(e.gbutton.which));
                    takeOver(e.gbutton.which);
                }
                break;
            default:
                break;
            }
        }

        void drain() // g_mutex held
        {
            std::vector<SDL_Event> events;
            {
                std::lock_guard<std::mutex> lock(g_queueMutex);
                events.swap(g_queue);
            }
            for (const SDL_Event &e : events)
                apply(e);
        }

        class SeatInput final : public bozo::libs::PadInput
        {
        public:
            void read(uint32_t, int player, bozo::libs::PadInputState &out) override
            {
                out = {};
                if (player < 0 || player >= kSeats)
                    return;
                static const bool background = SDL_getenv("PS2X_INPUT_BACKGROUND") && *SDL_getenv("PS2X_INPUT_BACKGROUND") == '1';
                std::lock_guard<std::mutex> lock(g_mutex);
                drain();
                const Seat &s = g_seat[player];
                if (SDL_GetKeyboardFocus() || background) {
                    if (s.pad)
                        out = bozo::app::input::padState(player, {}, gamepad(s.pad));
                    if (s.keyboard) {
                        bozo::app::input::Devices keys;
                        bool held[SDL_SCANCODE_COUNT];
                        for (int k = 0; k < SDL_SCANCODE_COUNT; ++k)
                            held[k] = g_keys[k] && !g_swallowed[k];
                        keys.keys = held, keys.keyCount = SDL_SCANCODE_COUNT, keys.mouseButtons = g_mouse;
                        merge(out, bozo::app::input::padState(0, keys, nullptr)); // the keyboard's bindings are player 1's
                    }
                }
                out.connected = player == 0 || s.pad || s.keyboard; // an empty seat has no controller in the multitap
            }

            void rumble(int player, bool small, uint8_t large) override
            {
                if (player < 0 || player >= kSeats)
                    return;
                bozo::app::input::Config &config = bozo::app::input::config(); // locks the mutex itself, once, to load input.ini
                int percent;
                {
                    std::lock_guard<std::mutex> lock(bozo::app::input::configMutex());
                    percent = std::clamp(config.players[player].rumble, 0, 100);
                }
                std::lock_guard<std::mutex> lock(g_mutex);
                SDL_Gamepad *g = g_seat[player].pad ? gamepad(g_seat[player].pad) : nullptr;
                const uint32_t want = (small ? 0x100u : 0u) | large;
                const uint64_t now = SDL_GetTicks();
                if (!g || (want == g_rumble[player] && now - g_rumbleAt[player] < 1000))
                    return; // sent already (a rumble runs for 2 s unless renewed)
                g_rumble[player] = want, g_rumbleAt[player] = now;
                SDL_RumbleGamepad(g, uint16_t(large * 257u * unsigned(percent) / 100u),
                                  small ? uint16_t(0xFFFFu * unsigned(percent) / 100u) : uint16_t(0), want ? 2000 : 0);
            }
        };
    }

    void handle(const SDL_Event &e)
    {
        switch (e.type) {
        case SDL_EVENT_GAMEPAD_ADDED:
        case SDL_EVENT_GAMEPAD_REMOVED:
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            std::lock_guard<std::mutex> lock(g_queueMutex);
            if (g_queue.size() < 1024) // the game thread drains it every pad read
                g_queue.push_back(e);
            break;
        }
        // For a player's log, when their controller does nothing: a device SDL has no mapping for, a window without the focus.
        case SDL_EVENT_JOYSTICK_ADDED:
            if (!SDL_IsGamepad(e.jdevice.which)) {
                const char *name = SDL_GetJoystickNameForID(e.jdevice.which);
                std::fprintf(stderr, "[pad] %s (%04x:%04x) is not a gamepad SDL knows: not used\n", name ? name : "?",
                             SDL_GetJoystickVendorForID(e.jdevice.which), SDL_GetJoystickProductForID(e.jdevice.which));
            }
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            std::fprintf(stderr, "[pad] the window %s\n", e.type == SDL_EVENT_WINDOW_FOCUS_GAINED ? "has the focus" : "lost the focus: no input");
            break;
        default:
            break;
        }
    }

    bozo::libs::PadInput &input()
    {
        static SeatInput in;
        return in;
    }

    void setTyping(bool (*typing)()) { g_typing = typing; }

    void setStage(Stage (*stage)()) { g_stage = stage; }

    void beginAssign()
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        drain();
        std::fill(std::begin(g_pending), std::end(g_pending), Seat{});
        g_assigning = true, g_taken = false, g_next = 0, g_since = SDL_GetTicksNS();
    }

    std::string prompt(bool xbox)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        drain();
        if (!g_assigning)
            return "";
        std::string s = "Player " + std::to_string(g_next + 1) + ": ";
        s += g_taken ? "taken, use another" : std::string("press ") + (xbox ? "A" : "Cross") + " or Enter";
        return s + "  (" + (xbox ? "B" : "Circle") + " / Esc: done)";
    }

    Seat seat(int n)
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        drain();
        return g_seat[n];
    }
}
