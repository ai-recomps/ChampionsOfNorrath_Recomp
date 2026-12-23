// The window's own look for the 3D picture: depth shading, glow, gamma, contrast and colour saturation, drawn over the finished 3D and
// under the 2D (the engine's setPicturePass, cmake/bozo_engine_fetch.cmake). Menus, movies and the inventory's figure keep
// the game's colours. Kept in picture.ini in the user folder (CON_PICTURE_CONFIG names another file), set on the Display page.
#pragma once

#include "con_menu.h"

#include <string>

namespace con::picture
{
    // Before the window opens: reads picture.ini and gives the renderer the pass.
    void install(const std::string &configDir);
    // Any thread.
    con::menu::Picture settings();
    void set(const con::menu::Picture &picture); // and saves it
}
