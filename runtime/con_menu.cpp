// CoN's Options menu in pages, a Quit to Desktop row on the title screen's main menu, and its memory card texts
// reworded for local saves.
//
// The game's menus are tables of 16-byte rows {label key, type, value pointer, flags} ending in a row whose label is 0;
// that end row's second word holds the cursor (low 7 bits). Types: 0 an action, 3 on / off, 4 a slider, 5 a gap; flag
// bit 0 skips a row. menuRun (0x192F38) moves the cursor and changes values; its caller reads accept and back from the
// same pad afterwards, and acts on the cursor's row number (row 3 opens the controller setup).
//
// While an Options table (the pause menu's or the title screen's) is shown, its rows are borrowed: a top page lists
// Audio, Controls, Display, Gameplay and Online, each page the game's own rows for it (copied, so menuRun still changes them
// natively) and ours (the window's settings) with a Back row. Accept and back are answered here and eaten, so the
// caller never acts on a borrowed row's number; the controller setup row gives the table back with the cursor on row 3
// and lets accept through. Back on the top page gives the table back and lets back through: the game leaves Options.
//
// The main menu's table (0x4286E0: Start New Game, Load Saved Game, Options, Credits) has no room after its end row:
// the mode menu (0x428730: Normal Game, Internet Game) starts there. While the main menu is the one drawn, run or
// positioned, its rows become Singleplayer (Start New Game's row), Multiplayer (a copy of Options' row), Load Saved Game,
// Options, Credits and Quit to Desktop, over the mode menu's two rows; any other menu given to those three functions
// puts all seven back. The game acts on a row's label key, not its number, so Multiplayer opens Options (here on a
// page with Local Co-op and Online Multiplayer; back there leaves it) and Quit means nothing to it (accept on it is eaten here and closes the program).
// Start on that page connects while the page is up (con_net.h), leaves Options, and answers the main menu with accept on a
// row renamed to the front end's developer item "Start Net Game": the game goes online by itself from there.
// Start New Game leads to the mode menu, which is never shown now: on Singleplayer it is answered with accept on Normal
// Game, on its way back with back (the main menu), both pressed on the pad the game reads. Next is the players menu
// (0x4287F0), answered the same way with one player. Local Co-op leaves Options, answers the main menu with accept on
// Start New Game, and does show the players menu, without its first row.
//
// Two native instruction sites in menuDraw (0x1934A8) write the texts: after a row's label is copied (0x1937E8: our
// names, and the values of our rows), and before the row is measured and drawn (0x1938BC: "Label : value" becomes
// "Label   < value >", "Label..." becomes "Label").
//
// frontEndInit (0x1C96B0) is wrapped so that the credits follow the good end.
//
// textGetString (0x1671F8) is wrapped to reword the memory card texts in place; a new text must not be longer than
// the game's, and keeps its printf arguments in order (or drops them all).
#include "con_menu.h"

#include "con_camera.h"

#include "con_functions.h"
#include "con_loot.h"
#include "con_net.h"
#include "con_saves.h"
#include "con_widescreen.h"

#include "bozo/context.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace con::race_class
{
    void textGetString(uint8_t *rdram, R5900Context *ctx, Runtime *rt);
}

namespace con::menu
{
    namespace
    {
        constexpr uint32_t kMenuRun = 0x00192f38u, kMenuDraw = 0x001934a8u, kMenuSetPos = 0x001940e0u;
        constexpr uint32_t kMainMenu = 0x004286e0u, kModeMenu = 0x00428730u, kPlayersMenu = 0x004287f0u, kMainWords = 28; // 7 rows
        constexpr uint32_t kSingleRow = kMainMenu, kMultiRow = kMainMenu + 16, kQuitRow = kMainMenu + 80;
        constexpr uint32_t kQuitRowKey = 0x0046ab10u; // "menu_normalgame", any key: the label site names the row
        constexpr uint32_t kStartNetKey = 0x0046c070u; // "Start Net Game", which no menu lists but the front end acts on
        constexpr uint32_t kOursFrom[] = {0, 2, 1, 2, 3}; // the game's rows behind ours; Quit and the end row follow
        constexpr uint32_t kOursOf[] = {0, 2, 3, 4}, kGameOf[] = {0, 2, 1, 2, 3, 0}; // cursor rows, game <-> ours
        constexpr uint32_t kTextGetString = 0x001671f8u;
        constexpr uint32_t kFrontEndInit = 0x001c96b0u, kStartInCredits = 0x00484bdeu; // its argument, kept
        // bozo:native kMenuSites
        constexpr uint32_t kMenuSites[] = {0x001937e8u, 0x001938bcu};
        constexpr uint32_t kLabelSite = 0x001937e8u, kRestyleSite = 0x001938bcu;

        constexpr uint32_t kTables[] = {0x0037eff0u, 0x00428880u}; // Options in the pause menu, on the title screen
        constexpr uint32_t kFrontPads = 0x0034beb8u, kPadStride = 88u; // menuRun's pads when it is given none
        constexpr uint32_t kAcceptMask = 0x0048404cu, kBackMask = 0x00484048u;
        constexpr uint32_t kLeft = 0x408000u, kRight = 0x802000u;
        constexpr uint32_t kControllerRow = 3;
        constexpr uint32_t kMaxRows = 16;

        uint8_t *g_ram = nullptr;
        uint32_t ld32(uint32_t a) { uint32_t v; std::memcpy(&v, g_ram + (a & 0x1ffffffu), 4); return v; }
        uint16_t ld16(uint32_t a) { uint16_t v; std::memcpy(&v, g_ram + (a & 0x1ffffffu), 2); return v; }
        uint8_t ld8(uint32_t a) { return g_ram[a & 0x1ffffffu]; }
        void st32(uint32_t a, uint32_t v) { std::memcpy(g_ram + (a & 0x1ffffffu), &v, 4); }
        void st16(uint32_t a, uint16_t v) { std::memcpy(g_ram + (a & 0x1ffffffu), &v, 2); }

        // ---- The pages -------------------------------------------------------------------------------------------
        enum Page { Closed, Top, AudioPage, ControlsPage, DisplayPage, GameplayPage, OnlinePage, MultiPage };
        enum Own { Game = 0, Open, Mode, Scale, Size, Smooth, Texture, Contrast, Saturation, Gamma, Glow, Shading, Relief, Sharp, Detail, Camera, Beams, Aspect, Local, Back, Assign, NetCharacter, NetMode, NetCode, NetRelay, NetStatus, NetStart };
        struct Item
        {
            const char *name;
            Own own;
            uint32_t row; // the game's row (own == Game) or the page an Open item opens
        };
        // In alphabetical order, as shown.
        const std::vector<Item> kPages[] = {
            {},
            {{"Audio", Open, AudioPage}, {"Controls", Open, ControlsPage}, {"Display", Open, DisplayPage},
             {"Gameplay", Open, GameplayPage}, {"Online", Open, OnlinePage}},
            {{"Effects Volume", Game, 2}, {"Music Volume", Game, 1}, {"Stereo", Game, 7}, {"Back", Back, 0}},
            {{"Assign Controllers", Assign, 0}, {"Controller Setup...", Game, kControllerRow},
             {"Reverse Camera Inputs", Game, 5}, {"Vibration", Game, 6}, {"Back", Back, 0}},
            {{"Anti-Aliasing", Smooth, 0}, {"Aspect Ratio", Aspect, 0}, {"Brightness", Game, 0}, {"Color Saturation", Saturation, 0},
             {"Contrast", Contrast, 0}, {"Depth Shading", Shading, 0}, {"Display Mode", Mode, 0}, {"Gamma", Gamma, 0}, {"Glow", Glow, 0},
             {"Internal Resolution", Scale, 0}, {"Sharpness", Sharp, 0}, {"Surface Relief", Relief, 0}, {"Texture Detail", Detail, 0}, {"Texture Smoothing", Texture, 0}, {"Window Size", Size, 0},
             {"Back", Back, 0}},
            {{"Blood", Game, 8}, {"Camera", Camera, 0}, {"Chat Text", Game, 11}, {"Combat Camera Swivel", Game, 4},
             {"Damage Text", Game, 10}, {"Loot Beams", Beams, 0}, {"Player Markers", Game, 12}, {"Subtitles", Game, 9}, {"Back", Back, 0}},
            {{"Start", NetStart, 0}, {"Character", NetCharacter, 0}, {"Mode", NetMode, 0}, {"Room Code", NetCode, 0}, {"Relay", NetRelay, 0},
             {"Status", NetStatus, 0}, {"Back", Back, 0}},
            {{"Local Co-op", Local, 0}, {"Online Multiplayer", Open, OnlinePage}, {"Back", Back, 0}}, // the main menu's Multiplayer
        };
        constexpr float kScales[] = {0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f};
        constexpr int kSamples[] = {0, 2, 4, 8}, kSmoothing[] = {0, 1, 2, 4, 8, 16}, kDetails[] = {1, 2, 4};
        constexpr const char *kAmounts[] = {"Off", "Low", "Medium", "High"};
        constexpr const char *kModes[] = {"Windowed", "Fullscreen", "Borderless"};

        std::mutex g_videoLock;
        std::function<Video()> g_getVideo;
        std::function<void(const Video &)> g_setVideo;
        std::function<void()> g_quit;
        std::function<void()> g_assignBegin;
        std::function<std::string()> g_assignPrompt; // "" when not assigning
        uint32_t g_assignHold = 0; // menu calls left that eat the pad's presses, after an assignment (its last press is still held)
        Video g_video; // what the page shows: the window's, ahead of it by our last change

        uint32_t g_table = 0;          // the Options table borrowed, 0 when none is
        uint32_t g_rows = 0;           // its rows before the end row
        uint32_t g_saved[4 * (kMaxRows + 1)]{};
        Page g_page = Closed;
        bool g_direct = false;          // the Multiplayer page was opened from the main menu: back there leaves Options
        bool g_leave = false;           // Options is given back: press back for menuRun's caller
        bool g_toLocal = false;         // Local Co-op was chosen: on the way out of Options
        bool g_left = false;            // Options was just given back: until the next menuRun it is on its way out
        Page g_resume = Closed;        // the page to show when the table is shown again (back from the controller setup)

        // ---- The Online page: net.ini's settings (con_net.h), saved at once; Start uses them -------------------------
        constexpr const char *kNetModes[] = {"host", "join", "lan"};
        constexpr const char *kNetModeNames[] = {"Host", "Join", "LAN"};
        constexpr const char kCodeChars[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
        net::Settings g_net;
        std::vector<saves::Character> g_characters; // in the card's saves, as the page opened
        enum class Go { No, Connecting, Leaving }; // Start was pressed: waiting for the relay, then on the way out of Options
        Go g_go = Go::No;
        enum class Edit { None, Code, Relay };
        std::atomic<Edit> g_edit{Edit::None};
        std::string g_buf;             // the text being edited
        uint32_t g_pos = 0;            // the code character being edited
        std::mutex g_keysLock;
        std::string g_keys;            // typed keys (8 = backspace) from the window's thread

        uint32_t pressed(uint32_t pad, uint32_t eat = 0);
        int netModeIndex() { for (int i = 0; i < 3; ++i) if (g_net.mode == kNetModes[i]) return i; return 0; }
        void netSave() { net::save(g_net); }

        int netCharacter() // -1: a new one
        {
            for (size_t i = 0; i < g_characters.size(); ++i)
                if (g_characters[i].id == g_net.character)
                    return int(i);
            return -1;
        }

        void netChange(Own own, int step)
        {
            if (own == NetCharacter) {
                const int n = int(g_characters.size()) + 1, i = (netCharacter() + 1 + step + n) % n;
                g_net.character = i ? g_characters[size_t(i - 1)].id : "";
                netSave();
            }
            else if (own == NetMode) {
                const std::string before = g_net.mode;
                g_net.mode = kNetModes[(netModeIndex() + step + 3) % 3];
                if (g_net.mode == "host" && before != "host")
                    g_net.room = net::newRoomCode(); // the host's code is made up, not typed
                netSave();
            }
            else if (own == NetCode && g_net.mode == "host") {
                g_net.room = net::newRoomCode();
                netSave();
            }
            else if (own == NetCode && g_net.mode == "join") {
                g_edit = Edit::Code, g_pos = 0;
                g_buf = g_net.room.size() == 6 ? g_net.room : "AAAAAA";
            }
            else if (own == NetStart && g_table == kTables[1]) {
                g_go = Go::Connecting;
                net::start(g_net);
            }
            else if (own == NetRelay) {
                g_edit = Edit::Relay;
                g_buf = g_net.relay;
            }
        }

        void netEdit(uint32_t pad)
        {
            std::string keys;
            {
                std::lock_guard<std::mutex> lock(g_keysLock);
                keys.swap(g_keys);
            }
            const uint32_t accept = ld32(kAcceptMask), back = ld32(kBackMask);
            const uint32_t bits = pressed(pad);
            pressed(pad, ~0u); // while editing, the pad (and the keys the pad's bindings share) belong to the editor
            const bool code = g_edit == Edit::Code;
            auto commit = [&] {
                (code ? g_net.room : g_net.relay) = g_buf;
                netSave();
                g_edit = Edit::None;
            };
            for (char k : keys) {
                if (k == 8)
                    code ? void(g_pos = g_pos ? g_pos - 1 : 0) : void(g_buf.empty() ? void() : g_buf.pop_back());
                else if (code) {
                    const char c = char(std::toupper(static_cast<unsigned char>(k)));
                    if (c && std::strchr(kCodeChars, c)) {
                        g_buf[g_pos++] = c;
                        if (g_pos == 6)
                            return commit();
                    }
                }
                else if (g_buf.size() < 60)
                    g_buf += k;
            }
            if (!keys.empty())
                return;
            if (bits & back)
                g_edit = Edit::None;
            else if (bits & accept) {
                if (!code || ++g_pos == 6)
                    commit();
            }
            else if (code && (bits & (kLeft | kRight))) {
                const int n = int(sizeof kCodeChars - 1);
                const char *at = std::strchr(kCodeChars, g_buf[g_pos]);
                const int i = at ? int(at - kCodeChars) : 0;
                g_buf[g_pos] = kCodeChars[(i + ((bits & kRight) ? 1 : n - 1)) % n];
            }
        }

        std::string netLabel(Own own)
        {
            const bool relayMode = g_net.mode == "host" || g_net.mode == "join";
            switch (own) {
            case NetCharacter: {
                const int i = netCharacter();
                return "Character : " + (i < 0 ? std::string("New") : g_characters[size_t(i)].name);
            }
            case NetMode: return std::string("Mode : ") + kNetModeNames[netModeIndex()];
            case NetCode:
                if (!relayMode)
                    return "Room Code : -";
                if (g_edit == Edit::Code) {
                    std::string s = g_buf;
                    s.insert(g_pos + 1, "]"), s.insert(g_pos, "[");
                    return "Room Code : " + s;
                }
                return "Room Code : " + (g_net.room.empty() ? std::string("-") : g_net.room);
            case NetRelay:
                return "Relay : " + (g_edit == Edit::Relay ? g_buf + "_" : g_net.relay.empty() ? "not set" : g_net.relay);
            case NetStatus: return net::status(g_net);
            case NetStart:
                return g_table != kTables[1] ? "Start from the title screen" : g_go != Go::No ? "Connecting..."
                       : g_net.mode == "join" ? "Join Game" : "Start Game";
            default: return "";
            }
        }

        bool isOptions(uint32_t rows) { return rows == kTables[0] || rows == kTables[1]; }

        // The pressed buttons of the pad menuRun reads (all four front-end pads when it is given none); `eat` clears
        // them there, for menuRun and for its caller.
        uint32_t pressed(uint32_t pad, uint32_t eat)
        {
            uint32_t all = 0;
            for (uint32_t i = 0; i < (pad ? 1u : 4u); ++i) {
                const uint32_t p = pad ? pad : kFrontPads + kPadStride * i;
                const uint32_t bits = ld32(p + 16);
                all |= bits;
                if (eat & bits) // +16 what menuRun reads, +12 what its callers read, +8 held
                    for (const uint32_t field : {8u, 12u, 16u})
                        st32(p + field, ld32(p + field) & ~eat);
            }
            return all;
        }

        uint32_t endRow() { return g_table + 16u * uint32_t(kPages[g_page].size()); }

        void show(Page page, uint32_t cursor)
        {
            g_page = page;
            g_edit = Edit::None;
            g_direct = g_direct && (page == OnlinePage || page == MultiPage);
            if (page == OnlinePage) {
                g_net = net::load();
                g_characters = saves::characters();
                if (netCharacter() < 0)
                    g_net.character.clear(); // that save is gone
                if (g_net.mode == "host" && g_net.room.empty()) {
                    g_net.room = net::newRoomCode();
                    netSave();
                }
            }
            const std::vector<Item> &items = kPages[page];
            uint32_t at = g_table;
            for (const Item &item : items) {
                if (item.own == Game)
                    for (uint32_t w = 0; w < 4; ++w)
                        st32(at + 4 * w, g_saved[4 * item.row + w]);
                else
                    st32(at, g_saved[0]), st32(at + 4, 0), st32(at + 8, 0), st32(at + 12, 0); // any key: the label site names it
                at += 16;
            }
            st32(at, 0), st32(at + 4, cursor), st32(at + 8, 0), st32(at + 12, 0);
        }

        void open(uint32_t rows)
        {
            uint32_t n = 0;
            while (n < kMaxRows && ld32(rows + 16 * n))
                ++n;
            g_table = rows;
            g_rows = n;
            for (uint32_t i = 0; i < std::size(g_saved); ++i) // our longest page reaches past the end row
                g_saved[i] = ld32(rows + 4 * i);
            {
                std::lock_guard<std::mutex> lock(g_videoLock);
                if (g_getVideo)
                    g_video = g_getVideo();
            }
            show(g_resume ? g_resume : Top, 0);
            g_resume = Closed;
        }

        void close()
        {
            for (uint32_t i = 0; i < std::size(g_saved); ++i)
                st32(g_table + 4 * i, g_saved[i]);
            g_table = 0;
            g_page = Closed;
            g_left = true;
        }

        // The value `step` places after the last one that is not over `now`, around the end.
        template <size_t N> int stepped(const int (&values)[N], int now, int step)
        {
            int at = 0;
            for (int i = 0; i < int(N); ++i)
                if (values[i] <= now)
                    at = i;
            return values[size_t((at + step + int(N)) % int(N))];
        }

        int percent(int now, int step, int low, int high) // in fives, around the end
        {
            now += 5 * step;
            return now > high ? low : now < low ? high : now;
        }

        void change(Own own, int step)
        {
            if (own == Camera)
                return con::camera::setShoulder(!con::camera::shoulder());
            if (own == Beams)
                return con::loot::setBeams(!con::loot::beams());
            if (own == Aspect) {
                const int n = int(con::widescreen::kAspects.size());
                return con::widescreen::setChoice((con::widescreen::choice() + step + n) % n);
            }
            std::lock_guard<std::mutex> lock(g_videoLock);
            Video &v = g_video;
            if (own == Mode)
                v.mode = (v.mode + step + 3) % 3;
            else if (own == Scale) {
                int at = 0;
                for (int i = 0; i < int(std::size(kScales)); ++i)
                    if (kScales[i] <= v.renderScale + 0.01f)
                        at = i;
                const int n = int(std::size(kScales));
                v.renderScale = kScales[(at + step + n) % n];
            }
            else if (own == Size && !v.sizes.empty()) {
                int at = 0;
                for (int i = 0; i < int(v.sizes.size()); ++i)
                    if (v.sizes[i].first * v.sizes[i].second <= v.width * v.height)
                        at = i;
                const int n = int(v.sizes.size());
                std::tie(v.width, v.height) = v.sizes[size_t((at + step + n) % n)];
            }
            else if (own == Smooth)
                v.antiAliasing = stepped(kSamples, v.antiAliasing, step);
            else if (own == Texture)
                v.textureSmoothing = stepped(kSmoothing, v.textureSmoothing, step);
            else if (own == Contrast)
                v.picture.contrast = percent(v.picture.contrast, step, 50, 150);
            else if (own == Saturation)
                v.picture.saturation = percent(v.picture.saturation, step, 0, 200);
            else if (own == Gamma)
                v.picture.gamma = percent(v.picture.gamma, step, 50, 200);
            else if (own == Glow)
                v.picture.glow = (v.picture.glow + step + 4) % 4;
            else if (own == Shading)
                v.picture.shading = (v.picture.shading + step + 4) % 4;
            else if (own == Relief)
                v.picture.relief = (v.picture.relief + step + 4) % 4;
            else if (own == Sharp)
                v.picture.sharpness = (v.picture.sharpness + step + 4) % 4;
            else if (own == Detail)
                v.textureDetail = stepped(kDetails, v.textureDetail, step);
            if (g_setVideo)
                g_setVideo(v);
        }

        void press(uint32_t pad, uint32_t bits) // for menuRun's caller, once it returns
        {
            const uint32_t p = pad ? pad : kFrontPads;
            st32(p + 12, ld32(p + 12) | bits);
        }

        // While Start connects, the page only takes back (give up). True when Options is to be left for the game.
        bool connecting(uint32_t pad)
        {
            const uint32_t bits = pressed(pad);
            pressed(pad, ~0u);
            if (bits & ld32(kBackMask)) {
                net::stop();
                g_go = Go::No;
                return false;
            }
            const net::Link link = net::link();
            if (link == net::Link::Connecting)
                return false;
            g_go = link == net::Link::Ready ? Go::Leaving : Go::No; // failed: the status row says why
            return g_go == Go::Leaving;
        }

        void up() // from a page to the one that opened it
        {
            if (g_page == MultiPage)
                g_leave = true, close();
            else if (g_direct)
                show(MultiPage, 1);
            else
                show(Top, uint32_t(g_page - AudioPage));
        }

        void input(uint32_t rows, uint32_t pad)
        {
            if (g_table && rows != g_table)
                close(); // the game went to another menu with the table borrowed
            if (!isOptions(rows))
                return;
            if (!g_table)
                open(rows);
            if (g_assignPrompt && !g_assignPrompt().empty())
                g_assignHold = 20;
            if (g_assignHold) {
                --g_assignHold;
                pressed(pad, ~0u); // the presses are the assignment's, not the menu's
                return;
            }
            if (g_page == OnlinePage && g_edit != Edit::None)
                return netEdit(pad);
            const std::vector<Item> &items = kPages[g_page];
            const uint32_t cursor = ld32(endRow() + 4) & 127u;
            const uint32_t accept = ld32(kAcceptMask), back = ld32(kBackMask);
            const uint32_t bits = pressed(pad);
            if (bits & back) {
                if (g_page == Top || g_page == MultiPage) {
                    close(); // let it through: the game leaves Options
                    return;
                }
                pressed(pad, back);
                up();
                return;
            }
            if (cursor >= items.size())
                return;
            const Item &item = items[cursor];
            if (bits & accept) {
                if (item.own == Game && item.row == kControllerRow) {
                    g_resume = g_page;
                    close(); // let it through on row 3: the game opens the controller setup
                    st32(rows + 16 * g_rows + 4, (ld32(rows + 16 * g_rows + 4) & ~127u) | kControllerRow);
                    return;
                }
                pressed(pad, accept);
                if (item.own == Open)
                    show(Page(item.row), 0);
                else if (item.own == Back)
                    up();
                else if (item.own == Local) {
                    g_toLocal = g_leave = true;
                    close();
                }
                else if (item.own == Game && ld32(g_table + 16 * cursor + 4) == 3) {
                    const uint32_t value = ld32(g_table + 16 * cursor + 8);
                    st32(value, ld32(value) ? 0 : 1);
                }
                else if (item.own == Assign) {
                    if (g_assignBegin)
                        g_assignBegin();
                }
                else if (item.own >= NetCharacter)
                    netChange(item.own, 1);
                else if (item.own != Game)
                    change(item.own, 1);
                return;
            }
            if ((bits & (kLeft | kRight)) && item.own != Game && item.own != Open && item.own != Back && item.own != Local && item.own != Assign) {
                if (item.own == NetMode || item.own == NetCharacter)
                    netChange(item.own, (bits & kRight) ? 1 : -1);
                else if (item.own < NetCharacter)
                    change(item.own, (bits & kRight) ? 1 : -1);
            }
        }

        // ---- The main menu's rows --------------------------------------------------------------------------------
        uint32_t g_main[kMainWords]; // the game's seven rows, from the first time the main menu is seen
        bool g_haveMain = false, g_toPlayers = false, g_fromMulti = false; // g_fromMulti: Options was entered by Multiplayer
        bool g_solo = true, g_toParty = false; // Singleplayer, not Local Co-op, was chosen; the players menu is on its way in, not back
        bool secondPad() { return ld32(kFrontPads + kPadStride + 4u) != 0; } // what the game gives the players menu's rows by

        bool mainShown() { return ld32(kMultiRow) == ld32(kMainMenu + 48); } // Options' key twice: only ours

        void setRow(uint32_t row, uint32_t key, uint32_t cursor)
        {
            st32(row, key), st32(row + 4, cursor), st32(row + 8, 0), st32(row + 12, 0);
        }

        void syncMain(uint32_t menu)
        {
            if ((menu == kMainMenu) == mainShown())
                return;
            if (menu == kMainMenu) {
                if (!g_haveMain)
                    for (uint32_t i = 0; i < kMainWords; ++i)
                        g_main[i] = ld32(kMainMenu + 4 * i);
                g_haveMain = true;
                const uint32_t end = ld32(kMainMenu + 68), cursor = end & 127u;
                for (uint32_t r = 0; r < 5; ++r)
                    for (uint32_t w = 0; w < 4; ++w)
                        st32(kMainMenu + 16 * r + 4 * w, g_main[4 * kOursFrom[r] + w]);
                setRow(kQuitRow, kQuitRowKey, 0);
                setRow(kQuitRow + 16, 0, (end & ~127u) | ((cursor == 2 && g_fromMulti) || (cursor == 0 && !g_solo) ? 1u : kOursOf[cursor < 4 ? cursor : 0]));
            }
            else if (g_haveMain) {
                const uint32_t end = ld32(kQuitRow + 20), cursor = end & 127u;
                for (uint32_t i = 0; i < kMainWords; ++i)
                    st32(kMainMenu + 4 * i, g_main[i]);
                st32(kMainMenu + 68, (end & ~127u) | kGameOf[cursor < 6 ? cursor : 0]);
            }
        }

        void put(uint32_t text, const std::string &s)
        {
            for (char ch : s)
                st16(text, uint16_t(static_cast<unsigned char>(ch))), text += 2;
            st16(text, 0);
        }

        // After a row's label is copied to `text`: our pages' names, and our rows' values.
        void label(uint32_t row, uint32_t text)
        {
            if ((row == kSingleRow || row == kMultiRow || row == kQuitRow) && mainShown()) {
                put(text, row == kSingleRow ? "Singleplayer" : row == kMultiRow ? "Multiplayer" : "Quit to Desktop");
                return;
            }
            if (row == kPlayersMenu && !g_solo) { // only seen when no second controller is there
                put(text, "Connect a second controller");
                return;
            }
            if (!g_table || row < g_table || row >= endRow())
                return;
            const Item &item = kPages[g_page][(row - g_table) / 16];
            if (item.own == Assign && g_assignPrompt) {
                if (const std::string ask = g_assignPrompt(); !ask.empty()) {
                    put(text, ask);
                    return;
                }
            }
            if (item.own >= NetCharacter) {
                put(text, netLabel(item.own).substr(0, 100));
                return;
            }
            std::lock_guard<std::mutex> lock(g_videoLock);
            const Video &v = g_video;
            char value[64] = "";
            switch (item.own) {
            case Mode: std::snprintf(value, sizeof value, "%s", kModes[v.mode % 3]); break;
            case Size:
                if (v.width) std::snprintf(value, sizeof value, "%dx%d", v.width, v.height);
                else std::snprintf(value, sizeof value, "-");
                break;
            case Scale:
                if (v.width)
                    std::snprintf(value, sizeof value, "%d%% (%dx%d)", int(v.renderScale * 100.0f + 0.5f),
                                  int(float(v.width) * v.renderScale + 0.5f), int(float(v.height) * v.renderScale + 0.5f));
                else
                    std::snprintf(value, sizeof value, "%d%%", int(v.renderScale * 100.0f + 0.5f));
                break;
            case Smooth:
                if (v.antiAliasing) std::snprintf(value, sizeof value, "%dx", v.antiAliasing);
                else std::snprintf(value, sizeof value, "Off");
                break;
            case Texture:
                if (v.textureSmoothing > 1) std::snprintf(value, sizeof value, "%dx", v.textureSmoothing);
                else std::snprintf(value, sizeof value, "%s", v.textureSmoothing ? "Trilinear" : "Off");
                break;
            case Contrast: std::snprintf(value, sizeof value, "%d%%", v.picture.contrast); break;
            case Saturation: std::snprintf(value, sizeof value, "%d%%", v.picture.saturation); break;
            case Gamma: std::snprintf(value, sizeof value, "%d%%", v.picture.gamma); break;
            case Glow: std::snprintf(value, sizeof value, "%s", kAmounts[v.picture.glow]); break;
            case Shading: std::snprintf(value, sizeof value, "%s", kAmounts[v.picture.shading]); break;
            case Relief: std::snprintf(value, sizeof value, "%s", kAmounts[v.picture.relief]); break;
            case Sharp: std::snprintf(value, sizeof value, "%s", kAmounts[v.picture.sharpness]); break;
            case Detail:
                if (v.textureDetail > 1) std::snprintf(value, sizeof value, "%dx", v.textureDetail);
                else std::snprintf(value, sizeof value, "Original");
                break;
            case Beams: std::snprintf(value, sizeof value, "%s", con::loot::beams() ? "On" : "Off"); break;
            case Aspect: std::snprintf(value, sizeof value, "%s", con::widescreen::kAspects[size_t(con::widescreen::choice())].name); break;
            case Camera: std::snprintf(value, sizeof value, "%s", con::camera::shoulder() ? "Over the Shoulder" : "Classic"); break;
            default: break;
            }
            std::string s = item.name;
            if (item.own == Open || item.own == Assign)
                s += "...";
            if (*value)
                s += std::string(" : ") + value;
            put(text, s);
        }

        // Just before a row is measured and drawn: "Label : value" -> "Label   < value >", "Label..." -> "Label".
        void restyle(uint32_t row, uint32_t text)
        {
            if (!g_table || row < g_table || row >= endRow())
                return;
            std::string s;
            for (uint32_t p = text;; p += 2) {
                const uint16_t ch = ld16(p);
                if (ch == 0)
                    break;
                if (ch >= 128 || s.size() >= 120)
                    return; // another language's accents: the game's text; the buffer holds 136 characters
                s += char(ch);
            }
            if (const auto at = s.find(" : "); at != std::string::npos)
                put(text, s.substr(0, at) + "   < " + s.substr(at + 3) + " >");
            else if (s.size() > 3 && s.ends_with("..."))
                put(text, s.substr(0, s.size() - 3));
        }

        // The players menu, before it is drawn or run: with one player on its first row, else without that row.
        void party()
        {
            const uint32_t end = kPlayersMenu + 64 + 4, cursor = ld32(end) & 127u;
            const bool hide = !g_solo && secondPad();
            st32(kPlayersMenu + 12, hide);
            if (hide ? cursor == 0 : cursor != 0)
                st32(end, (ld32(end) & ~127u) | uint32_t(hide));
        }

        void menuRun(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            g_ram = rdram;
            const uint32_t menu = getRegU32(ctx, 4), pad = getRegU32(ctx, 5);
            g_left = false;
            syncMain(menu);
            const uint32_t accept = ld32(kAcceptMask);
            if (menu == kModeMenu) { // never shown: pressed through, accept or back
                pressed(pad, ~0u);
                menuRun__FP4MenuP3padPi_0x192f38(rdram, ctx, rt);
                press(pad, g_toPlayers ? accept : ld32(kBackMask));
                g_toParty = g_toPlayers;
                if (const uint32_t cursor = kQuitRow + 20; !g_toPlayers && !g_solo) // back from Local Co-op: on Multiplayer
                    st32(cursor, (ld32(cursor) & ~127u) | 1u);
                g_toPlayers = false;
                return;
            }
            if (menu == kPlayersMenu) {
                party();
                if (g_solo)
                    pressed(pad, ~0u);
                else if (!secondPad())
                    pressed(pad, accept);
                menuRun__FP4MenuP3padPi_0x192f38(rdram, ctx, rt);
                if (g_solo)
                    press(pad, g_toParty ? accept : ld32(kBackMask));
                g_toParty = false;
                return;
            }
            if (g_go == Go::Connecting && menu == g_table) {
                const bool leave = connecting(pad);
                if (leave)
                    g_direct = false, close();
                menuRun__FP4MenuP3padPi_0x192f38(rdram, ctx, rt);
                if (leave)
                    press(pad, ld32(kBackMask));
                return;
            }
            if (g_go == Go::Leaving && menu == kMainMenu) {
                g_go = Go::No;
                pressed(pad, ~0u);
                net::enter();
                const uint32_t cursor = kQuitRow + 20;
                st32(cursor, (ld32(cursor) & ~127u) | 1u);
                st32(kMultiRow, kStartNetKey); // syncMain puts the row right when the title screen is back
                menuRun__FP4MenuP3padPi_0x192f38(rdram, ctx, rt);
                press(pad, accept);
                return;
            }
            if (g_toLocal && menu == kMainMenu) {
                g_toLocal = g_solo = false;
                g_toPlayers = true;
                pressed(pad, ~0u);
                const uint32_t cursor = kQuitRow + 20;
                st32(cursor, ld32(cursor) & ~127u);
                menuRun__FP4MenuP3padPi_0x192f38(rdram, ctx, rt);
                press(pad, accept);
                return;
            }
            if (menu == kMainMenu && mainShown() && (pressed(pad) & accept)) {
                const uint32_t cursor = ld32(kQuitRow + 20) & 127u;
                g_toPlayers = cursor == 0, g_fromMulti = cursor == 1;
                if (cursor == 0)
                    g_solo = true;
                if (cursor == 1)
                    g_resume = MultiPage, g_direct = true;
                if (cursor == 5) {
                    pressed(pad, accept);
                    if (g_quit)
                        g_quit();
                }
            }
            input(menu, pad);
            const bool leave = std::exchange(g_leave, false);
            menuRun__FP4MenuP3padPi_0x192f38(rdram, ctx, rt);
            if (leave)
                press(pad, ld32(kBackMask));
        }

        void menuDraw(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            g_ram = rdram;
            const uint32_t menu = getRegU32(ctx, 6);
            const bool raw = isOptions(menu) && menu != g_table;
            const bool passed = menu == kModeMenu || (menu == kPlayersMenu && g_solo) || (menu == kMainMenu && (g_toLocal || g_go == Go::Leaving));
            if (menu == kPlayersMenu)
                party();
            if (passed || (raw && g_left)) {
                ctx->pc = getRegU32(ctx, 31); // the frame it is passed through, or left: not drawn
                return;
            }
            if (raw && !g_table)
                open(menu); // drawn before menuRun saw it: the game's own long list flashed for a frame
            syncMain(menu);
            menuDraw__FiiP4MenuUiUiP4FontP8_texturei_0x1934a8(rdram, ctx, rt);
        }

        void menuSetPos(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            g_ram = rdram;
            syncMain(getRegU32(ctx, 4));
            menuSetPos__FP4Menui_0x1940e0(rdram, ctx, rt);
        }

        // After the good end the game loop starts the front end in the credits, and main at once starts it again without
        // them, so the disc's game never shows them there. The second start keeps the flag; stopCredits clears it.
        void frontEndInit(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            g_ram = rdram;
            if (ld8(kStartInCredits))
                setRegU32(ctx, 4, 1);
            frontEndInit__Fi_0x1c96b0(rdram, ctx, rt);
        }

        // ---- Local saves: the memory card texts ------------------------------------------------------------------
        struct Text
        {
            const char *key;
            const char16_t *text;
        };
        constexpr Text kTexts[] = {
            {"MemcardError", u"Save Error"},
            {"MemcardAccess1", u"Accessing saved data,"},
            {"MemcardAccess2", u"please wait."},
            {"MemcardAccess1Post", u"Accessing saved data"},
            {"MemcardAccess2Post", u"please wait."},
            {"ConfigAccessPost", u"Accessing saved data..."},
            {"MemcardProblemCorrupt1", u"Save data is corrupt."},
            {"MemcardProblemMissing", u"Save data is missing."},
            {"MemcardProgress2", u"Do not close the game."},
            {"MemcardPS2", u"Local saves:"},
            {"ConfigTitle", u"Save Configuration"},
            {"ConfigAccess", u"Accessing saved data..."},
            {"ConfigNoCard1", u"No save file found."},
            {"ConfigRequestPort1", u"Which save file do you wish to use?"},
            {"ConfigFormat1", u"Set up save file now?"},
            {"MemcardBrowseNeedCard1Post", u"Save data not found"},
            {"MemcardNeedOld3", u"your save file is in place."},
            {"ImportPhase1Msg1Post", u"Select the save file that you"},
            {"MemcardNotFound", u"No save file found."},
            {"MemcardFormat", u"Local saves are not set up.  Set them up now?"},
            {"MemcardNone1", u"Caution! Saving is not available."},
            {"MemcardNone2", u"Start the game with a save file."},
            {"MemcardBadFormat1", u"Setting up local saves failed!"},
            {"MemcardNeedFreeSpaceBrowser", u"Not enough space in local saves to save data."},
            {"Memcard2NotFormatted", u"Local saves are not set up."},
            {"Memcard2NoConfigFiles", u"No save data found.  Create it now?"},
            {"Memcard2NeedSpace", u"Not enough space in local saves to save data."},
            {"Memcard2NoneBoot", u"Caution! Saving is not available this session."},
            {"Memcard2None", u"No save file found."},
            {"Memcard2BadFormat", u"Setting up local saves failed.  Please try again."},
            {"Memcard2FormatWait", u"Setting up local saves.  Do not close the game."},
            {"Memcard2SlotSelectionTitle", u"Select save file"},
            {"Memcard2SlotSelection", u"Which save file do you wish to use?\n\n"},
            {"Memcard2Delete", u"Deleting save game.  Do not close the game."},
            {"Memcard2OverwriteMsg", u"Overwriting saved data.  Do not close the game.\n\n"},
            {"Memcard2SaveMsg", u"Saving data.  Do not close the game.\n\n"},
            {"Memcard3SaveMsg", u"Saving data.  Do not close the game.\n\n"},
            {"MemcardNoLevels", u"No save data present."},
            {"MemcardMissingError", u"Save file is missing."},
            {"MemcardMissingError2", u"Save file was removed.  Please try again."},
            {"memcardNoCardsFound", u"No save file found:"},
            {"memcardPS2Search", u"Searching for saved data:"},
            {"memcardLoadGame", u"Loading saved data.  Do not close the game.\n\n"},
            {"memcardDeleteGame", u"Deleting saved data.  Do not close the game.\n\n"},
            {"MemcardFormatGood", u"Setup is complete!"},
        };

        void textGetString(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            g_ram = rdram;
            uint32_t key = getRegU32(ctx, 4);
            con::race_class::textGetString(rdram, ctx, rt);
            const uint32_t text = getRegU32(ctx, 2);
            if (ctx->leaving || !key || !text) // left mid-call: the dispatcher finishes it, v0 is not the text yet
                return;
            if (ld8(key) == '"')
                ++key;
            const uint8_t first = ld8(key);
            if (first != 'M' && first != 'm' && first != 'C' && first != 'I')
                return;
            for (const Text &t : kTexts) {
                uint32_t i = 0;
                while (t.key[i] && ld8(key + i) == uint8_t(t.key[i]))
                    ++i;
                if (t.key[i] || (ld8(key + i) && ld8(key + i) != '"'))
                    continue;
                for (i = 0; t.text[i]; ++i)
                    if (!ld16(text + 2 * i))
                        return; // longer than the game's text (or already reworded): leave it
                for (i = 0; t.text[i]; ++i)
                    st16(text + 2 * i, uint16_t(t.text[i]));
                st16(text + 2 * i, 0);
                return;
            }
        }
    }

    void setVideo(std::function<Video()> get, std::function<void(const Video &)> set)
    {
        std::lock_guard<std::mutex> lock(g_videoLock);
        g_getVideo = std::move(get);
        g_setVideo = std::move(set);
    }

    void setQuit(std::function<void()> quit) { g_quit = std::move(quit); }

    void typed(char key)
    {
        if (g_edit == Edit::None)
            return;
        std::lock_guard<std::mutex> lock(g_keysLock);
        g_keys += key;
    }

    void setAssign(std::function<void()> begin, std::function<std::string()> prompt)
    {
        g_assignBegin = std::move(begin);
        g_assignPrompt = std::move(prompt);
    }

    bool instruction(uint8_t *rdram, R5900Context *ctx, uint32_t pc)
    {
        if (pc == kLabelSite || pc == kRestyleSite) {
            g_ram = rdram;
            const uint32_t row = getRegU32(ctx, 17), text = getRegU32(ctx, 29) + 16u;
            if (pc == kLabelSite)
                label(row, text);
            else
                restyle(row, text);
        }
        return false;
    }

    void install(bozo::port::Registry &runtime)
    {
        (void)kMenuSites;
        runtime.registerFunction(kMenuRun, &menuRun);
        runtime.registerFunction(kMenuDraw, &menuDraw);
        runtime.registerFunction(kMenuSetPos, &menuSetPos);
        runtime.registerFunction(kTextGetString, &textGetString);
        runtime.registerFunction(kFrontEndInit, &frontEndInit);
    }
}
