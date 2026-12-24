// con: Champions of Norrath on BozoEngine in a window, on the host's clock. The game's data is the staged folder's
// SLUS_205.65 and disc.iso unless --elf and --iso say otherwise.
//
//   con [--iso image] [--elf SLUS_205.65] [--card-dir dir] [--width w --height h] [--fullscreen] [--no-vsync]
//       [--render-scale s] [--capture-dir dir] [--capture-frames n,n,...] [--quit-after n] [--pad-script [n=]file]...
//       [--print] [--no-sound] [--audio-latency ms] [--audio-stats] [--wav file]
#include "con_audio.h"
#include "con_buttons.h"
#include "con_saves.h"
#include "con_functions.h"
#include "con_camera.h"
#include "con_loot.h"
#include "con_menu.h"
#include "con_mods.h"
#include "con_name.h"
#include "con_net.h"
#include "con_picture.h"
#include "con_cheats.h"
#include "con_seats.h"
#include "con_state_options.h"
#include "con_widescreen.h"
#include "con_world.h"

#include "bozo/app/app.h"
#include "bozo/app/audio_device.h"
#include "bozo/app/determinism.h"
#include "bozo/app/device_pad.h"
#include "bozo/app/input_bindings.h"
#include "bozo/app/recomp_launcher.h"
#include "bozo/app/video_settings.h"
#include "bozo/app/window.h"
#include "bozo/audio/wav.h"
#include "bozo/ee/dispatcher.h"
#include "bozo/host/free_host.h"
#include "bozo/port.h"
#include "bozo/render/renderer.h"

#include <SDL3/SDL.h>

#include <cstdio>
#include <filesystem>
#include <sstream>
#include <string>

#ifndef BOZO_RUN_DEFAULT_ELF
#define BOZO_RUN_DEFAULT_ELF ""
#endif

#ifdef CON_ICON_RGBA
// Linux: the window's icon, 128 x 128 RGBA (docs/branding/norrath_icon_128.rgba); Windows takes the exe's (norrath.rc).
extern "C" const unsigned char con_icon_rgba[];
asm(".section .rodata\n.balign 16\n.global con_icon_rgba\ncon_icon_rgba:\n.incbin \"" CON_ICON_RGBA "\"\n.previous\n");
#endif

int main(int argc, char **argv)
{
    // Steam Controller / Steam Deck pads through SDL's own drivers, unless Steam itself runs us and
    // already offers them as a virtual pad. Idea from RecompStation/ChampionsReborn (MIT).
    if (!SDL_getenv("SteamAppId") && !SDL_getenv("SteamGameId") && !SDL_getenv("SteamOverlayGameId"))
    {
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_STEAM, "1");
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_STEAMDECK, "1");
    }
    bozo::app::Identity identity;
    identity.title = "Champions of Norrath";
    identity.folder = "CoN_Recomp";
    identity.xdgFolder = "con_recomp";
    identity.bootElf = "SLUS_205.65";
    identity.dataFolder = "game";
    bozo::app::setIdentity(identity);
    bozo::app::startLogging();
    bozo::app::installCrashHandler();

    bozo::host::FreeOptions opt;
    opt.elf = BOZO_RUN_DEFAULT_ELF;
    opt.realTime = true;
    opt.quiet = true;
    opt.gameTag = con::kGameTag;
    bozo::app::WindowOptions window;
    window.title = "Champions of Norrath (BozoEngine)";
    bozo::app::AudioOptions audio;
    bool sound = true;
    std::string wavPath;
    int width = 0, height = 0;
    bool fullscreen = false;
    float renderScale = 0.0f;
    for (int k = 1; k < argc; ++k)
    {
        const std::string a = argv[k];
        auto value = [&]() -> std::string { return k + 1 < argc ? argv[++k] : ""; };
        if (a == "--elf")
            opt.elf = value();
        else if (a == "--iso")
            opt.iso = value();
        else if (a == "--card-dir")
            opt.cardDir = value();
        else if (a == "--pad-script")
        {
            std::string v = value();
            int player = 1;
            if (v.size() > 2 && v[1] == '=' && v[0] >= '1' && v[0] <= '4')
            {
                player = v[0] - '0';
                v = v.substr(2);
            }
            (player == 1 ? opt.padScript : opt.playerScripts[static_cast<size_t>(player - 2)]) = v;
        }
        else if (a == "--width")
            width = std::stoi(value());
        else if (a == "--height")
            height = std::stoi(value());
        else if (a == "--fullscreen")
            fullscreen = true;
        else if (a == "--no-vsync")
            window.vsync = false;
        else if (a == "--render-scale")
            renderScale = std::stof(value());
        else if (a == "--capture-dir")
            window.captureDir = value();
        else if (a == "--capture-frames")
        {
            std::stringstream list(value());
            for (std::string item; std::getline(list, item, ',');)
                if (!item.empty())
                    window.captureFrames.push_back(std::stoull(item));
        }
        else if (a == "--quit-after")
            window.quitAfterFrames = std::stoull(value());
        else if (a == "--print")
            opt.printGameOutput = true;
        else if (a == "--no-sound")
            sound = false;
        else if (a == "--audio-latency")
            audio.latencyMs = std::stod(value());
        else if (a == "--audio-stats")
            audio.stats = true;
        else if (a == "--wav")
            wavPath = value();
        else if (con::stateOption(a, value, opt))
            ;
        else
        {
            std::fprintf(stderr, "usage: con [--save-state file --save-state-at n] [--load-state file [--load-state-at n]] [--iso image] [--elf path] [--card-dir dir] [--width w] [--height h] [--fullscreen] "
                                 "[--no-vsync] [--render-scale s] [--capture-dir dir] [--capture-frames n,n,...] [--quit-after n] "
                                 "[--pad-script [n=]file]... [--print] [--no-sound] [--audio-latency ms] [--audio-stats] [--wav file]\n");
            return 2;
        }
    }
    bozo::app::video::loadAtStartup(window.width, window.height);
    {
        bozo::app::video::Settings &v = bozo::app::video::edited();
        if (width > 0 && height > 0)
            v.width = width, v.height = height;
        if (fullscreen)
            v.mode = bozo::app::video::WindowMode::Borderless;
        if (renderScale > 0.0f)
            v.renderScale = renderScale;
    }
    window.videoSettings = true;
    window.panel = false; // settings live in the game's own Options menu (con_menu.cpp)
    std::error_code ec;
    if (opt.elf.empty() || !std::filesystem::is_regular_file(opt.elf, ec))
    {
        std::string searched;
        const std::filesystem::path found = bozo::app::findGameData(&searched);
        if (found.empty())
        {
            std::fprintf(stderr, "con: no ELF (--elf); looked for the game data at\n%s", searched.c_str());
            return 2;
        }
        opt.elf = found.string();
    }
    if (opt.cardDir.empty() && !bozo::app::userDirectory().empty())
        opt.cardDir = bozo::app::userDirectory().string();
    if (opt.iso.empty())
    {
        const std::filesystem::path staged = std::filesystem::path(opt.elf).parent_path() / "disc.iso";
        if (std::filesystem::is_regular_file(staged, ec))
            opt.iso = staged.string();
    }
    if (opt.iso.empty())
    {
        std::fprintf(stderr, "con: no disc image (--iso, or disc.iso beside the ELF)\n");
        return 2;
    }
    bozo::det::setEnabled(false);

    const bozo::port::Port *port = bozo::port::port();
    bozo::port::Registry registry;
    con::net::setConfigDir(bozo::app::userDirectory().string()); // net.ini beside input.ini and video.ini
    con::picture::install(bozo::app::userDirectory().string()); // picture.ini, likewise
    con::camera::setConfigDir(bozo::app::userDirectory().string()); // camera.ini, likewise
    con::loot::setConfigDir(bozo::app::userDirectory().string()); // loot.ini, likewise
    con::widescreen::setConfigDir(bozo::app::userDirectory().string()); // aspect.ini, likewise
    con::mods::setConfigDir(bozo::app::userDirectory().string()); // mods.ini, likewise
    port->install(registry);
    con::menu::setVideo(
        [] {
            const bozo::app::video::Shared s = bozo::app::video::shared();
            con::menu::Video v;
            v.width = s.applied.width, v.height = s.applied.height;
            v.mode = static_cast<int>(s.applied.mode);
            v.renderScale = s.applied.renderScale;
            v.sizes = s.resolutions;
            v.antiAliasing = s.applied.antiAliasing;
            v.textureSmoothing = s.applied.textureSmoothing;
            v.textureDetail = s.applied.textureUpscale.factor;
            v.picture = con::picture::settings();
            return v;
        },
        [](const con::menu::Video &v) {
            bozo::app::video::Settings s = bozo::app::video::shared().applied;
            s.width = v.width, s.height = v.height;
            s.mode = static_cast<bozo::app::video::WindowMode>(v.mode);
            s.renderScale = v.renderScale;
            s.antiAliasing = v.antiAliasing;
            s.textureSmoothing = v.textureSmoothing;
            s.textureUpscale.factor = static_cast<uint8_t>(v.textureDetail);
            bozo::app::video::post(s, true);
            con::picture::set(v.picture);
        });
    con::menu::setQuit([] {
        SDL_Event quit{};
        quit.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&quit); // the window closes as on its close button
    });
    con::widescreen::setAspectSink([](float aspect) { bozo::app::setPictureAspect(aspect); });
    const std::vector<uint32_t> missing = bozo::port::undeclared(registry, con_external_table, con_external_count);
    if (!missing.empty())
    {
        std::fprintf(stderr, "%zu registered overrides are not externals of the generated code (regenerate)\n", missing.size());
        return 2;
    }

    bozo::host::FreeHost host(opt);
    bozo::ee::Dispatcher d(host);
    d.setFunctions(con_function_table, con_function_count, con_resume_table, con_resume_count);
    std::string error;
    if (!host.setUp(d, con_external_table, con_external_count, &registry, error))
    {
        std::fprintf(stderr, "con: %s\n", error.c_str());
        return 2;
    }
    con::audio::attach(host.libraries());
    con::saves::attach(host.libraries());
    con::addStateSection(host);
    host.onStateMessage = [](bool, const std::string &message) { bozo::app::notify(message); };
    host.libraries().softDouble = true;
    bozo::app::DevicePad pad;
    bool scripted = !opt.padScript.empty();
    for (const std::string &script : opt.playerScripts)
        scripted = scripted || !script.empty();
    if (!scripted) {
        host.libraries().pad.input = &con::seats::input(); // the seats' devices (con_seats.h), not DevicePad's player order
        host.libraries().cd.hostClock = true;
    }
    // The button prompts follow the last gamepad the player touched (plugged in, a button, a stick): PlayStation's own
    // glyphs for a PlayStation pad, Xbox's for any other. RecompLauncher's pad (RECOMPLAUNCHER_PAD) is the first guess.
    con::buttons::setXbox(bozo::app::recompLauncher().pad == bozo::app::PadStyle::Xbox);
    con::menu::setAssign([] { con::seats::beginAssign(); }, [] { return con::seats::prompt(con::buttons::xbox()); });
    con::seats::setTyping(&con::name::naming);
    con::seats::setStage([] {
        return con::cheats::playerCount() > 1       ? con::seats::Stage::Party
               : con::cheats::stats(0).present ? con::seats::Stage::Alone
                                               : con::seats::Stage::Menus;
    });
    SDL_AddEventWatch(
        [](void *, SDL_Event *e) {
            con::seats::handle(*e);
#ifdef CON_ICON_RGBA
            if (e->type == SDL_EVENT_WINDOW_SHOWN)
                if (SDL_Window *w = SDL_GetWindowFromID(e->window.windowID))
                    if (SDL_Surface *s = SDL_CreateSurfaceFrom(128, 128, SDL_PIXELFORMAT_RGBA32, const_cast<unsigned char *>(con_icon_rgba), 128 * 4))
                    {
                        SDL_SetWindowIcon(w, s);
                        SDL_DestroySurface(s);
                    }
#endif
            if (e->type == SDL_EVENT_KEY_DOWN && con::name::naming()) { // the character name (con_name.h)
                const SDL_Keycode k = e->key.key;
                const bool shift = bool(e->key.mod & SDL_KMOD_SHIFT) != bool(e->key.mod & SDL_KMOD_CAPS);
                if (k == SDLK_BACKSPACE)
                    con::name::typed(8);
                else if ((k == SDLK_RETURN || k == SDLK_KP_ENTER) && !e->key.repeat)
                    con::name::typed(13);
                else if (k >= 'a' && k <= 'z')
                    con::name::typed(char(shift ? k - 32 : k));
                else if ((k >= '0' && k <= '9') || k == ' ')
                    con::name::typed(char(k));
            } else if (e->type == SDL_EVENT_KEY_DOWN) { // the Online page's text entry (con_menu.h)
                const SDL_Keycode k = e->key.key;
                if (k == SDLK_BACKSPACE)
                    con::menu::typed(8);
                else if ((k >= 'a' && k <= 'z') || (k >= '0' && k <= '9') || k == '.' || k == '-')
                    con::menu::typed(char(k));
                else if (k == ';' && (e->key.mod & SDL_KMOD_SHIFT))
                    con::menu::typed(':');
            }
            SDL_JoystickID id = 0;
            if (e->type == SDL_EVENT_GAMEPAD_ADDED || e->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)
                id = e->type == SDL_EVENT_GAMEPAD_ADDED ? e->gdevice.which : e->gbutton.which;
            else if (e->type == SDL_EVENT_GAMEPAD_AXIS_MOTION && (e->gaxis.value > 16000 || e->gaxis.value < -16000))
                id = e->gaxis.which;
            if (id) {
                const SDL_GamepadType type = SDL_GetGamepadTypeForID(id);
                con::buttons::setXbox(type != SDL_GAMEPAD_TYPE_PS3 && type != SDL_GAMEPAD_TYPE_PS4 && type != SDL_GAMEPAD_TYPE_PS5);
            }
            return true;
        },
        nullptr);
    const std::string pads = scripted ? std::string("the scripts") : "the PC's devices (" + bozo::app::input::configPath() + ")";
    std::fprintf(stderr, "con: user folder %s, memory cards in %s, pads from %s\n", bozo::app::userDirectory().string().c_str(),
                 opt.cardDir.empty() ? "memory" : opt.cardDir.c_str(), pads.c_str());
    // Which release a player's log is from: con_build.py writes built_<version>.ini beside the game.
    for (const auto &entry : std::filesystem::directory_iterator(bozo::app::executableDirectory(), ec))
        if (const std::string name = entry.path().filename().string(); name.rfind("built_", 0) == 0 && name != "built_from.ini")
            std::fprintf(stderr, "con: %s\n", name.c_str());
    std::fprintf(stderr, "con: %s, %zu overrides, ELF %s, disc %s\n", port->title, registry.functions().size(), opt.elf.c_str(),
                 opt.iso.c_str());

    bozo::app::AudioDevice device(audio);
    bozo::audio::WavWriter wav;
    if (!wavPath.empty() && !wav.open(wavPath))
        std::fprintf(stderr, "con: cannot write %s\n", wavPath.c_str());
    if (sound)
        device.open();
    if (device.isOpen() || wav.isOpen())
        host.onAudio = [&](uint64_t, const int16_t *samples, size_t count) {
            device.push(samples, count);
            wav.write(samples, count);
        };

    bozo::render::Renderer::instance().setEnabled(true);
    con::world::setDiscImage(opt.iso);

    bozo::app::Game game;
    game.run = [&]
    {
        const uint64_t frames = host.run();
        if (device.isOpen())
            device.close();
        wav.close();
        std::fprintf(stderr, "con: the game ended after %llu frames: %s\n", static_cast<unsigned long long>(frames),
                     host.endReason().empty() ? "every thread ended" : host.endReason().c_str());
        return host.endReason().rfind("FAULT", 0) == 0 ? 1 : 0;
    };
    game.stop = [&] { host.requestStop(); };
    game.framesEnded = [&] { return host.framesEnded(); };
    // No save states: the game saves only at its save pillars.
    return bozo::app::runWindow(window, game, &pad);
}
