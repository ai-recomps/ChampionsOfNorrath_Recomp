#pragma once
// Online play settings (net.ini in the user folder), shared with the Online page of the Options menu (con_menu.cpp).
// con_net.cpp says how the game talks to its peers.

#include <cstdint>
#include <string>

namespace con::net
{
    struct Settings
    {
        std::string mode = "host";          // host (opens a room on the relay), join (enters one), lan
        std::string room;                   // the relay's room code: 6 of A-Z 2-9 without I and O
        std::string relay;                  // host:port of tools/relay/relay.py; players type it in, none is built in
        std::string me = "127.0.0.1", peers; // LAN: this machine's address, the others' (comma list)
        unsigned port = 3000;               // LAN: the game's port
        std::string level = "kelethin";     // where a new game starts
        std::string character;              // con_saves.h's id of a saved one; empty: a new one, made on the way
    };

    // The user folder net.ini lives in (empty, headless: no file; CON_NET_CONFIG names one).
    void setConfigDir(const std::string &dir);
    Settings load(); // net.ini, or Host. Only what the Online page offers: nothing goes online before start()
    bool save(const Settings &settings);
    std::string newRoomCode();

    // Going online from the title screen: start(), link() each frame until it is not Connecting (never waits), then
    // enter() just before the front end's "Start Net Game" item is pressed: character selection (not for a saved
    // character), then the game online.
    // stop() gives it up.
    enum class Link { Connecting, Ready, Failed };
    void start(const Settings &settings);
    Link link();
    void stop();
    void enter();
    void frame(); // once a frame

    // The Online page's status line for `settings`: this session's link when it runs them, else a look at the relay.
    std::string status(const Settings &settings);
}
