#include "con_state.h"

#include "con_audio.h"
#include "con_characters.h"
#include "con_cheats.h"
#include "con_decals.h"
#include "con_loot.h"
#include "con_overlay.h"
#include "con_particles.h"
#include "con_shadows.h"
#include "con_widescreen.h"
#include "con_world.h"

namespace con::graphics
{
    void state(bozo::state::Archive &a);
}

namespace con
{
    void state(bozo::state::Archive &a)
    {
        a.begin("audio");
        audio::state(a);
        a.end();
        a.begin("frame");
        graphics::state(a);
        widescreen::state(a);
        a.end();
        if (!a.loading())
            return;
        world::stateLoaded();
        characters::stateLoaded();
        overlay::stateLoaded();
        particles::clear();
        shadows::clear();
        decals::clear();
        loot::clear();
        cheats::stateLoaded();
    }

    std::string unsaveable() { return audio::unsaveable(); }
}
