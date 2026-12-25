// Online play, phase 0+1: the game's own lockstep netcode (netGameStep and friends) runs unmodified, over a native UDP
// transport that replaces the EE-side libinet wrappers (sceInetSendTo/RecvFrom/..., game code that would RPC to an IOP
// that does not exist here). Off until the player picks Multiplayer and Start on the title screen (con_menu.cpp): start()
// connects while the page is still up, then the menu presses the front end's own developer item "Start Net Game"
// (0x1c8fac: no SRS, DNAS or connect UI, kelethin, default players). It is sent to the character selection first, still
// offline; once the character is accepted (allDone) the game goes online and to its waiting screen. Until then every
// override here passes through to the game's code.
//
// The waiting screen's own packets carry the characters: "I am here" the sender's, "start" everyone's, with the player
// order, so each peer makes the same players. The host starts with Cross once everyone in the room has a character.
//
// A saved character skips the selection. Its whole save (con_save_image.h) goes to every other player on the waiting
// screen: "I am here" names it by its hash, who lacks it asks for its parts, and nobody can start before all have all.
// The first player's save is the game that goes on, with the others' characters put into it, as the game's own online
// start did (0x12f214); is that player new, or the save of a finished game, a new one starts with the saved characters.
//
// Settings: net.ini in the user folder (mode, room, relay, me, peers, port, level, character; the Online page writes it). Its mode is
// only what the page offers, it never starts anything by itself.
// For tests, the environment starts online at boot instead, without the title screen, each variable over net.ini:
//   CON_NET_MODE=lan|host|join  (CON_NET=1 alone means lan, 0 off)
//   LAN:  CON_NET_ME=a.b.c.d  this machine's address: bound to, and reported to the game as its own (two instances on one
//                        machine use 127.0.0.1 and 127.0.0.2); CON_NET_PEERS=a,b the other machines (the game's LAN
//                        broadcast, 192.168.1.255, is sent to each of them instead); CON_NET_PORT=3000
//   host/join: CON_NET_RELAY=host:port (tools/relay/relay.py, default port 3001), CON_NET_ROOM=<6-character code> (host:
//                        made up if empty). The relay gives each client a slot 0-3, and slot n is the game's peer
//                        10.77.0.(4-n): that is how the game tells its peers apart, so the relay path never sees real addresses.
//                        The highest address is player 0, who alone may drop a silent player and without whom the others'
//                        game ends: the host, who has slot 0.
//   CON_NET_LEVEL=kelethin  the level every peer starts in;  CON_NET_LOG=1  log every sceInet call and its first bytes
//
// The game finds its peers by itself: 0xbd3d pings, 0xbd3e start (netStartNetworkGameFrame, 0x12c8f8), then input lockstep.
// The game needs a few pad presses before main() (window: press START/X; headless: --pad-script 300:START/8, 420:CROSS/8,
// 540:START/8, 660:CROSS/8). After that no CROSS: held on the waiting screen it starts the game with the peers found so far.
// The USB voice chat (commProcessReal) is a no-op: its lgAudEnumerate waits on an IOP device that does not exist.
// Do not post-process a guest function's results after calling it from an override: a thread stop inside it unwinds past
// the override, and the function later finishes by itself (so levelName is set up front instead, in gameLoop).
// An sceInetAddress is 16 bytes with the IPv4 address at +4..+7, last octet first (the game's own convention).
#include "con_net.h"

#include "con_functions.h"
#include "con_guest.h"
#include "con_mods.h"
#include "con_overlay.h"
#include "con_race_class.h"
#include "con_release.h"
#include "con_save_image.h"
#include "con_saves.h"

#include "bozo/context.h"
#include "bozo/libs/libraries.h"
#include "bozo/port.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <cerrno>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <random>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace con::net
{
    namespace
    {
        // Sockets: Winsock on Windows, BSD sockets elsewhere. Both are non-blocking UDP.
#ifdef _WIN32
        using Socket = SOCKET;
        const Socket kNoSocket = INVALID_SOCKET;
        bool netUp() // Winsock, once, before getaddrinfo or the first socket
        {
            static const bool up = [] { WSADATA w; return WSAStartup(MAKEWORD(2, 2), &w) == 0; }();
            return up;
        }
        Socket udpSocket()
        {
            const Socket s = netUp() ? ::socket(AF_INET, SOCK_DGRAM, 0) : kNoSocket;
            u_long on = 1;
            if (s != kNoSocket)
                ioctlsocket(s, FIONBIO, &on);
            return s;
        }
        void closeSocket(Socket s) { closesocket(s); }
        void waitReadable(Socket s, int ms)
        {
            WSAPOLLFD p{s, POLLRDNORM, 0};
            WSAPoll(&p, 1, ms);
        }
#else
        using Socket = int;
        const Socket kNoSocket = -1;
        bool netUp() { return true; }
        Socket udpSocket()
        {
            const Socket s = ::socket(AF_INET, SOCK_DGRAM, 0);
            if (s != kNoSocket)
                fcntl(s, F_SETFL, fcntl(s, F_GETFL, 0) | O_NONBLOCK);
            return s;
        }
        void closeSocket(Socket s) { ::close(s); }
        void waitReadable(Socket s, int ms)
        {
            pollfd p{s, POLLIN, 0};
            poll(&p, 1, ms);
        }
#endif

        constexpr uint32_t kRamMask = 0x1ffffffu;
        constexpr uint32_t kInetCreate = 0x2e5348u, kInetClose = 0x2e5400u, kInetRecvFrom = 0x2e5510u,
                           kInetSendTo = 0x2e56d0u, kInetGetInterfaceList = 0x2e58a8u, kInetInterfaceControl = 0x2e5930u,
                            
                           kSifSearchModuleByName = 0x2dcc68u;
        constexpr uint32_t kInitChars = 0x2cfe98u, kGameLoop = 0x2cf048u, kNetInit = 0x131170u, kNetStart = 0x135110u;
        // gp-relative: netNetworkMode, netBroadCastStart (bytes), gameDifficulty, the game's random seed, "the waiting screen
        // was shown" (words); levelName
        constexpr uint32_t kNetworkMode = 0x41c7u, kBroadCastStart = 0x41c6u, kGameDifficulty = 0x2d18u, kRandomSeed = 0x3b98u,
                           kNetStarted = 0x12f0u;
        constexpr uint32_t kLevelName = 0x34b660u, kPlayerName = 0x484c28u, kStartLevelSource = 0x4838a8u;
        constexpr uint32_t kGuestFrame = 0x100u;
        // The players' records, the packed ones the game makes for its online start, and (gp-relative) its word for loadRamSlot
        constexpr uint32_t kPlayers = 0x408600u, kPacked = 0x7e05e0u, kSyncQuestItems = 0x2a5cu;
        // The way through the character selection: the front end's item (after its gameResetGameState call, and the level name it
        // copies), the levels the selection goes to, numPlayers (gp-relative); the waiting screen's print of a peer, the
        // accept button's character in the font
        constexpr uint32_t kNetItemReset = 0x1c8fecu, kNetItemLevel = 0x46bf40u, kAfterAccept = 0x4389b8u, kAfterBack = 0x4389f8u,
                           kPlayerCount = 0x34b8u, kWaitingLine = 0x12cf20u, kAcceptGlyph = 0x483f70u;

        using Clock = std::chrono::steady_clock;
        using GuestFunction = void (*)(uint8_t *, R5900Context *, Runtime *);

        struct Member // someone on the waiting screen
        {
            race_class::Choice choice{};
            uint32_t save = 0, size = 0; // the hash of a saved character's packed save (0: a new one) and its size
            uint32_t have = 0;           // digest() there: what they know of everyone
        };

        struct Save // of a saved character, ours or on its way here
        {
            save_image::Bytes packed, image; // the image once it is whole and right
            std::vector<bool> got;           // the parts of `packed`
        };

        struct State
        {
            bool on = false, log = false, started = false; // on: the overrides answer (from the first start on, to the end)
            uint16_t port = 3000;
            std::string level = "kelethin"; // CON_NET_LEVEL
            in_addr me{}, broadcastGuard{};
            std::vector<in_addr> peers;
            Socket sock = kNoSocket;
            // relay (host / join): the room's slots are the game's peers, 10.77.0.(4-slot)
            bool relay = false;
            Settings cfg;                // what was started last
            std::string error;           // why that start failed
            Clock::time_point begun{}, lastHello{};
            sockaddr_in relayAddr{};
            int slot = -1;
            uint32_t mask = 0;
            std::string refused;
            Clock::time_point lastSend{}, lastRecv{};
            // From the title screen (not from the environment, which starts the default players at once)
            bool entering = false;  // the menu's press is on its way
            bool choosing = false;  // in the character selection
            bool chosen = false;    // `mine` is made
            bool playing = false;   // the start packet was taken
            bool loading = false;   // and someone brings a saved character
            Member mine{};
            Clock::time_point unlike{}; // when someone's game was last seen that would not stay in step with ours
            std::map<uint32_t, Member, std::greater<>> known; // by address (key()), in the game's player order
            std::map<uint32_t, Save> saves; // by hash
            Clock::time_point lastAsk{};
        } g;

        std::string g_configDir;

        uint8_t *at(uint8_t *rdram, uint32_t address) { return rdram + (address & kRamMask); }

        uint32_t stackArg(uint8_t *rdram, R5900Context *ctx, int n) // o32-style: arguments past the eighth, at sp+0
        {
            uint32_t v;
            std::memcpy(&v, at(rdram, getRegU32(ctx, 29) + 4u * static_cast<uint32_t>(n)), 4);
            return v;
        }

        void ret(R5900Context *ctx, int32_t value)
        {
            setReturnS32(ctx, value);
            ctx->pc = getRegU32(ctx, 31);
        }

        std::string dotted(const uint8_t *sce) // IPv4 at +4..+7, last octet first
        {
            char text[16];
            std::snprintf(text, sizeof text, "%u.%u.%u.%u", sce[7], sce[6], sce[5], sce[4]);
            return text;
        }

        void toSce(in_addr ip, uint8_t *sce)
        {
            std::memset(sce, 0, 16);
            const auto *b = reinterpret_cast<const uint8_t *>(&ip.s_addr); // network order: first octet first
            sce[4] = b[3];
            sce[5] = b[2];
            sce[6] = b[1];
            sce[7] = b[0];
        }

        in_addr fromSce(const uint8_t *sce)
        {
            in_addr ip;
            auto *b = reinterpret_cast<uint8_t *>(&ip.s_addr);
            b[0] = sce[7];
            b[1] = sce[6];
            b[2] = sce[5];
            b[3] = sce[4];
            return ip;
        }

        void hexdump(const char *what, const uint8_t *p, uint32_t n)
        {
            std::fprintf(stderr, "[con:net] %s %u bytes:", what, n);
            for (uint32_t i = 0; i < n && i < 16; ++i)
                std::fprintf(stderr, " %02x", p[i]);
            std::fprintf(stderr, "\n");
        }

        void logCall(const char *name, R5900Context *ctx)
        {
            if (g.log)
                std::fprintf(stderr, "[con:net] %s(a0=%x a1=%x a2=%x a3=%x t0=%x t1=%x t2=%x t3=%x)\n", name, getRegU32(ctx, 4),
                             getRegU32(ctx, 5), getRegU32(ctx, 6), getRegU32(ctx, 7), getRegU32(ctx, 8), getRegU32(ctx, 9),
                             getRegU32(ctx, 10), getRegU32(ctx, 11));
        }

        void openSocket()
        {
            if (g.sock != kNoSocket)
                return;
            g.sock = udpSocket();
            if (g.sock == kNoSocket)
                return;
            const int on = 1;
            setsockopt(g.sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&on), sizeof on);
            sockaddr_in a{};
            a.sin_family = AF_INET;
            a.sin_addr = g.me;
            if (g.relay)
                a.sin_addr.s_addr = htonl(INADDR_ANY);
            a.sin_port = g.relay ? 0 : htons(g.port); // relay: any port, the relay answers to where it heard us
            if (bind(g.sock, reinterpret_cast<sockaddr *>(&a), sizeof a) != 0)
            {
                std::fprintf(stderr, "[con:net] bind %s:%u failed: %s\n", inet_ntoa(g.me), g.port, std::strerror(errno));
                closeSocket(g.sock);
                g.sock = kNoSocket;
            }
            else if (!g.relay)
                std::fprintf(stderr, "[con:net] listening on %s:%u\n", inet_ntoa(g.me), g.port);
        }

        in_addr virtualIp(int slot)
        {
            in_addr ip;
            ip.s_addr = htonl((10u << 24) | (77u << 16) | static_cast<uint32_t>(4 - slot));
            return ip;
        }

        void relaySend(const void *data, uint32_t len)
        {
            g.lastSend = Clock::now();
            sendto(g.sock, static_cast<const char *>(data), static_cast<int>(len), 0, reinterpret_cast<const sockaddr *>(&g.relayAddr), sizeof g.relayAddr);
        }

        void relayData(int dest, const uint8_t *data, uint32_t len) // dest: slot, or 0xff every other member
        {
            uint8_t packet[2048];
            if (len > sizeof packet - 2)
                return;
            packet[0] = 0x02;
            packet[1] = static_cast<uint8_t>(dest);
            std::memcpy(packet + 2, data, len);
            relaySend(packet, len + 2);
        }

        // The next game packet from the room (copied to buf, from slot `src`): its length, or -1 with nothing waiting.
        // The relay's own messages (welcome, members, refusal) are taken on the way.
        int relayRecv(uint8_t *buf, uint32_t cap, int &src)
        {
            for (;;)
            {
                uint8_t d[2048];
                sockaddr_in from{};
                socklen_t fromLen = sizeof from;
                const ssize_t n = recvfrom(g.sock, reinterpret_cast<char *>(d), sizeof d, 0, reinterpret_cast<sockaddr *>(&from), &fromLen);
                if (n < 1)
                    return -1;
                if (from.sin_addr.s_addr != g.relayAddr.sin_addr.s_addr || from.sin_port != g.relayAddr.sin_port)
                    continue; // not from the relay
                g.lastRecv = Clock::now();
                if (d[0] == 0x83 && n >= 2)
                {
                    const uint32_t len = std::min<uint32_t>(static_cast<uint32_t>(n) - 2, cap);
                    std::memcpy(buf, d + 2, len);
                    src = d[1] & 3;
                    return static_cast<int>(len);
                }
                if (d[0] == 0x81 && n >= 3)
                {
                    g.slot = d[1] & 3, g.mask = d[2], g.refused.clear();
                    std::fprintf(stderr, "[con:net] relay: slot %d, players mask %x\n", g.slot, g.mask);
                }
                else if (d[0] == 0x82 && n >= 2)
                    g.mask = d[1];
                else if (d[0] == 0x84 && n >= 2)
                {
                    g.refused.assign(reinterpret_cast<char *>(d) + 2, static_cast<size_t>(n) - 2);
                    std::fprintf(stderr, "[con:net] relay refused: %s\n", g.refused.c_str());
                }
            }
        }

        void relayKeepalive() // NATs forget a quiet mapping, and the relay a quiet member
        {
            if (Clock::now() - g.lastSend > std::chrono::seconds(2))
            {
                const uint8_t ping = 0x03;
                relaySend(&ping, 1);
            }
        }

        // --- the waiting screen's packets ---
        constexpr uint32_t kHere = 0xbd3du, kStart = 0xbd3eu; // the game's, four bytes; ours go on after them
        constexpr uint32_t kAsk = 0xc0a5u, kPart = 0xc0a6u; // ours alone: parts of a save wanted, one of them
        constexpr size_t kHead = 8, kPlayer = 4 + sizeof(race_class::Choice) + 4, kHereSize = sizeof(race_class::Choice) + 12;
        constexpr size_t kPartSize = 1024, kAskParts = 24, kPartHead = kHead + 6; // the save's hash and the part's number
        constexpr auto kAskEvery = std::chrono::milliseconds(150);
        constexpr uint32_t kPackedMost = save_image::kSize + save_image::kSize / 0x4000u + 64u;
        constexpr uint32_t kPeers = 0x4e2280u, kPeerSize = 0x44e0u, kPeerLocal = 0x44d4u, kPeerCount = 0x4194u; // the last gp-relative
        constexpr uint32_t kPadPressed = 0x34bec4u, kCross = 0x40u;

        // After the word: the same only in games that stay in step (another version's rules or another mods.ini's loot do not).
        uint32_t mark() { return mods::stamp(mods::file(), CON_RELEASE); }
        bool unlike() { return Clock::now() - g.unlike < std::chrono::seconds(3); } // they call several times a second

        uint32_t key(const uint8_t *address) // the game's four bytes, last octet first: it orders players by that, highest first
        {
            return uint32_t(address[0]) << 24 | uint32_t(address[1]) << 16 | uint32_t(address[2]) << 8 | address[3];
        }
        uint32_t key(in_addr ip)
        {
            uint8_t sce[16];
            toSce(ip, sce);
            return key(sce + 4);
        }
        uint32_t ownKey() { return key(g.relay ? virtualIp(std::max(g.slot, 0)) : g.me); }

        int missing() // room members without a character yet; forgets those who left
        {
            if (!g.relay) // shortcut: a LAN has no member list, so Cross can leave out who still chooses; ask net.ini's peers if that bites
                return 0;
            int without = 0;
            for (int slot = 0; slot < 4; ++slot)
                if (!(g.mask >> slot & 1))
                    g.known.erase(key(virtualIp(slot)));
                else
                    without += !g.known.contains(key(virtualIp(slot)));
            return without;
        }
        bool starter() { return !g.relay || g.slot == std::countr_zero(g.mask); } // the host, or whoever is left first

        std::string printable(const std::string &s)
        {
            std::string out = s;
            for (char &c : out)
                if (c < 32 || c > 126)
                    c = '?';
            return out;
        }

        std::string describe(const Member &m)
        {
            const auto save = g.saves.find(m.save);
            const bool whole = m.save && save != g.saves.end() && !save->second.image.empty();
            return printable(race_class::describe(m.choice)) +
                   (whole ? ", level " + std::to_string(save_image::record(save->second.image, 0)[save_image::kRank]) : "");
        }

        // The same number for everyone who knows of the same players and has all their saves; 0 while one is missing.
        uint32_t digest()
        {
            save_image::Bytes all;
            for (const auto &[address, member] : g.known)
            {
                if (member.save && g.saves[member.save].image.empty())
                    return 0;
                for (const uint32_t n : {address, member.save})
                    for (int shift = 0; shift < 32; shift += 8)
                        all.push_back(uint8_t(n >> shift));
            }
            return std::max(save_image::hash(all), 1u);
        }

        bool shared() // everyone has what they need to start
        {
            const uint32_t own = digest();
            return own && std::all_of(g.known.begin(), g.known.end(), [&](const auto &m) { return m.first == ownKey() || m.second.have == own; });
        }

        void append(std::vector<uint8_t> &out, uint32_t n) { out.insert(out.end(), reinterpret_cast<uint8_t *>(&n), reinterpret_cast<uint8_t *>(&n) + 4); }

        std::vector<uint8_t> head(uint32_t word)
        {
            std::vector<uint8_t> out;
            append(out, word), append(out, mark());
            return out;
        }

        void sendOne(const void *data, uint32_t len, in_addr ip, uint16_t port);

        void sendTo(uint32_t address, const std::vector<uint8_t> &data) // one other player
        {
            if (g.relay)
                return relayData(4 - int(address >> 24), data.data(), uint32_t(data.size()));
            in_addr ip;
            const uint8_t octets[4] = {uint8_t(address), uint8_t(address >> 8), uint8_t(address >> 16), uint8_t(address >> 24)};
            std::memcpy(&ip.s_addr, octets, 4);
            sendOne(data.data(), uint32_t(data.size()), ip, g.port);
        }

        void askForSaves() // the first parts still missing of each, again and again: what gets lost is asked for again
        {
            if (Clock::now() - g.lastAsk < kAskEvery)
                return;
            g.lastAsk = Clock::now();
            for (const auto &[address, member] : g.known)
            {
                if (!member.save)
                    continue;
                Save &save = g.saves[member.save];
                if (!save.image.empty())
                    continue;
                if (save.packed.size() != member.size)
                    save.packed.assign(member.size, 0), save.got.assign((member.size + kPartSize - 1) / kPartSize, false);
                std::vector<uint8_t> ask = head(kAsk);
                append(ask, member.save);
                for (size_t i = 0, n = 0; i < save.got.size() && n < kAskParts; ++i)
                    if (!save.got[i])
                        ask.push_back(uint8_t(i)), ask.push_back(uint8_t(i >> 8)), ++n;
                sendTo(address, ask);
            }
        }

        // The two packets the game does not know, with this game's mark, from another player. shortcut: what a save's
        // levels hold is not checked beyond its sizes; it is a friend's save, and a bad one can only stop the game.
        void savePacket(uint32_t word, const uint8_t *data, size_t len, uint32_t address)
        {
            if (len < kHead + 4)
                return;
            const uint32_t hash = save_image::get<uint32_t>(data + kHead);
            const auto found = g.saves.find(hash);
            if (found == g.saves.end())
                return;
            Save &save = found->second;
            if (word == kAsk)
            {
                if (hash != g.mine.save)
                    return;
                for (size_t at = kHead + 4, n = 0; at + 2 <= len && n < kAskParts; at += 2, ++n)
                {
                    const size_t from = save_image::get<uint16_t>(data + at) * kPartSize;
                    if (from >= save.packed.size())
                        continue;
                    std::vector<uint8_t> part = head(kPart);
                    part.insert(part.end(), data + kHead, data + kHead + 4);
                    part.insert(part.end(), data + at, data + at + 2);
                    part.insert(part.end(), save.packed.begin() + long(from), save.packed.begin() + long(std::min(from + kPartSize, save.packed.size())));
                    sendTo(address, part);
                }
                return;
            }
            const size_t part = len >= kPartHead ? save_image::get<uint16_t>(data + kHead + 4) : save.got.size(), from = part * kPartSize;
            if (!save.image.empty() || part >= save.got.size() || save.got[part] || len - kPartHead != std::min(kPartSize, save.packed.size() - from))
                return;
            std::memcpy(save.packed.data() + from, data + kPartHead, len - kPartHead);
            save.got[part] = true;
            if (std::find(save.got.begin(), save.got.end(), false) != save.got.end())
                return;
            auto image = save_image::hash(save.packed) == hash ? save_image::unpack(save.packed) : std::nullopt;
            std::fprintf(stderr, "[con:net] a saved character of %zu bytes %s\n", save.packed.size(), image ? "arrived" : "is damaged");
            if (image)
                save.image = std::move(*image);
            else
                save.got.assign(save.got.size(), false);
        }

        // What goes out for one of the game's two packets; empty: not now.
        std::vector<uint8_t> outgoing(uint8_t *rdram, uint32_t word)
        {
            std::vector<uint8_t> out = head(word);
            if (word == kHere)
            {
                out.insert(out.end(), g.mine.choice.begin(), g.mine.choice.end());
                append(out, g.mine.save), append(out, g.mine.size), append(out, digest());
                return out;
            }
            uint32_t pad;
            std::memcpy(&pad, at(rdram, kPadPressed), 4);
            if (!(pad & kCross) || missing() || unlike() || !starter() || !g.known.contains(ownKey()) || g.known.size() > 4 || !shared())
                return {}; // the game itself would start as soon as it sees two
            for (const auto &[address, member] : g.known)
            {
                for (int shift = 24; shift >= 0; shift -= 8)
                    out.push_back(uint8_t(address >> shift));
                out.insert(out.end(), member.choice.begin(), member.choice.end());
                append(out, member.save);
            }
            return out;
        }

        // A packet for the game's waiting screen, from `address`. False: not for the game.
        bool incoming(uint8_t *rdram, uint32_t gp, const uint8_t *data, int &len, uint32_t address)
        {
            uint32_t word = 0;
            if (!g.chosen || len < 4)
                return true;
            std::memcpy(&word, data, 4);
            const bool ours = word == kAsk || word == kPart;
            if (word != kHere && word != kStart && !ours)
                return true;
            if (g.playing)
                return false; // the start packet comes eight times
            const uint32_t own = mark();
            if (size_t(len) < kHead || std::memcmp(data + 4, &own, 4) != 0)
            {
                g.unlike = Clock::now();
                return false;
            }
            if (ours)
            {
                savePacket(word, data, size_t(len), address);
                return false;
            }
            const size_t rest = size_t(len) - kHead;
            const auto choice = [&](size_t from) {
                race_class::Choice c;
                std::memcpy(c.data(), data + from, c.size());
                return c;
            };
            len = 4;
            if (word == kHere)
            {
                if (rest != kHereSize)
                    return false;
                const uint8_t *more = data + kHead + sizeof(race_class::Choice);
                const Member m{choice(kHead), save_image::get<uint32_t>(more), save_image::get<uint32_t>(more + 4), save_image::get<uint32_t>(more + 8)};
                if (m.save && (!m.size || m.size > kPackedMost))
                    return false;
                g.known[address] = m;
                return true;
            }
            const size_t count = rest / kPlayer;
            if (rest % kPlayer || count < 1 || count > 4)
                return false;
            std::map<uint32_t, Member, std::greater<>> players;
            for (size_t i = 0; i < count; ++i)
            {
                const size_t from = kHead + i * kPlayer;
                Member &m = players[key(data + from)];
                m.choice = choice(from + 4), m.save = save_image::get<uint32_t>(data + from + kPlayer - 4);
                if (m.save && (!g.saves.contains(m.save) || g.saves[m.save].image.empty()))
                    return false; // the starter waits until everyone has them (shared())
            }
            if (players.size() != count || !players.contains(ownKey()) || !players.contains(address))
                return false;
            uint32_t slot = 0;
            for (const auto &[who, made] : players)
            {
                uint8_t *peer = at(rdram, kPeers + slot * kPeerSize);
                for (int i = 0; i < 4; ++i)
                    peer[i] = uint8_t(who >> (24 - 8 * i));
                const uint32_t port = g.port;
                std::memcpy(peer + 4, &port, 4);
                peer[kPeerLocal] = who == ownKey();
                race_class::choose(rdram, slot++, made.choice);
            }
            std::memcpy(at(rdram, gp - kPeerCount), &slot, 4);
            g.known = std::move(players);
            g.loading = std::any_of(g.known.begin(), g.known.end(), [](const auto &m) { return m.second.save != 0; });
            race_class::enforce(rdram, !g.loading); // else netStart makes them
            g.playing = true;
            return true;
        }

        void hangUp() // leaves the room and closes the socket
        {
            if (g.sock != kNoSocket && g.relay && g.slot >= 0)
            {
                const uint8_t bye = 0x04;
                relaySend(&bye, 1);
            }
            if (g.sock != kNoSocket)
                closeSocket(g.sock);
            g.sock = kNoSocket;
            g.slot = -1, g.mask = 0, g.refused.clear();
            g.entering = g.choosing = g.chosen = g.playing = g.loading = false;
            g.mine = {};
            g.known.clear();
            g.saves.clear();
        }

        // Host names are looked up on a thread of their own: a slow or missing name server must not stop the picture.
        enum class Found { Pending, Yes, No };
        struct Lookup
        {
            struct Job
            {
                std::atomic<Found> found{Found::Pending};
                sockaddr_in address{};
            };
            std::string key;
            std::shared_ptr<Job> done, running; // the last answer, and the lookup that will replace it
            Clock::time_point at{};             // when `running` was begun
        } lookup;

        bool resolve(const std::string &hostPort, sockaddr_in &out)
        {
            const size_t colon = hostPort.rfind(':');
            const std::string host = hostPort.substr(0, colon), port = colon == std::string::npos ? "3001" : hostPort.substr(colon + 1);
            addrinfo hints{}, *list = nullptr;
            hints.ai_family = AF_INET;
            hints.ai_socktype = SOCK_DGRAM;
            if (host.empty() || getaddrinfo(host.c_str(), port.c_str(), &hints, &list) != 0 || !list)
                return false;
            out = *reinterpret_cast<sockaddr_in *>(list->ai_addr);
            freeaddrinfo(list);
            return true;
        }

        constexpr const char *kNoRelay = "type the relay address first";

        // The address of `hostPort`, never waiting. An answer is used for a minute (the relay's address can change), a
        // failure for 10 s; the old one stands while a new one is on its way.
        Found find(const std::string &hostPort, sockaddr_in &out)
        {
            Lookup &l = lookup;
            if (hostPort != l.key)
                l = {}, l.key = hostPort;
            if (l.running && l.running->found != Found::Pending)
                l.done = std::move(l.running), l.running = nullptr;
            const auto age = std::chrono::seconds(l.done && l.done->found == Found::Yes ? 60 : 10);
            if (!l.running && (!l.done || Clock::now() - l.at > age))
            {
                l.running = std::make_shared<Lookup::Job>();
                l.at = Clock::now();
                if (!netUp())
                    l.running->found = Found::No;
                else
                    std::thread([job = l.running, hostPort] {
                        job->found = resolve(hostPort, job->address) ? Found::Yes : Found::No;
                    }).detach();
            }
            if (!l.done)
                return Found::Pending;
            out = l.done->address;
            return l.done->found;
        }

        Link fail(const std::string &why)
        {
            std::fprintf(stderr, "[con:net] %s\n", why.c_str());
            hangUp();
            g.error = why;
            return Link::Failed;
        }

        void inetCreate(uint8_t *, R5900Context *ctx, Runtime *)
        {
            logCall("sceInetCreate", ctx);
            openSocket();
            ret(ctx, g.sock != kNoSocket ? 1 : -0x21c); // the connection id the game keeps; 0 or less is failure
        }

        void inetZero(uint8_t *, R5900Context *ctx, Runtime *) // Open, LibnetInitialize, Terminate, CtlDownInterface, SifMInitRpc
        {
            logCall("sceInet(0)", ctx);
            ret(ctx, 0);
        }

        void inetClose(uint8_t *, R5900Context *ctx, Runtime *)
        {
            logCall("sceInetClose", ctx);
            hangUp();
            ret(ctx, 0);
        }

        void searchModule(uint8_t *, R5900Context *ctx, Runtime *) { ret(ctx, -1); } // not a modem

        void getInterfaceList(uint8_t *rdram, R5900Context *ctx, Runtime *)
        {
            logCall("sceInetGetInterfaceList", ctx);
            if (const uint32_t out = getRegU32(ctx, 6))
            {
                const int32_t id = 1;
                std::memcpy(at(rdram, out), &id, 4);
            }
            ret(ctx, 1);
        }

        void interfaceControl(uint8_t *rdram, R5900Context *ctx, Runtime *) // (cd, buf, ifid, 9, &myaddr, 16)
        {
            logCall("sceInetInterfaceControl", ctx);
            while (link() == Link::Connecting) // started at boot, or the game opens the network again; the menu's start has its slot
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            if (getRegU32(ctx, 7) == 9 && getRegU32(ctx, 8))
                toSce(g.relay ? virtualIp(std::max(g.slot, 0)) : g.me, at(rdram, getRegU32(ctx, 8)));
            ret(ctx, 0);
        }

        void sendOne(const void *data, uint32_t len, in_addr ip, uint16_t port)
        {
            sockaddr_in to{};
            to.sin_family = AF_INET;
            to.sin_addr = ip;
            to.sin_port = htons(port);
            sendto(g.sock, static_cast<const char *>(data), static_cast<int>(len), 0, reinterpret_cast<sockaddr *>(&to), sizeof to);
        }

        // sceInetSendTo(cd, buf, cid, data, len, flags*, addr*, port, timeout)
        void inetSendTo(uint8_t *rdram, R5900Context *ctx, Runtime *)
        {
            logCall("sceInetSendTo", ctx);
            uint32_t len = getRegU32(ctx, 8);
            const uint8_t *data = at(rdram, getRegU32(ctx, 7)), *addr = at(rdram, getRegU32(ctx, 10));
            const uint16_t port = static_cast<uint16_t>(getRegU32(ctx, 11));
            if (g.sock == kNoSocket)
                return ret(ctx, -0x21e);
            if (g.log)
            {
                std::fprintf(stderr, "[con:net]   to %s:%u ", dotted(addr).c_str(), port);
                hexdump("send", data, len);
            }
            std::vector<uint8_t> own;
            uint32_t word = 0;
            if (g.chosen && !g.playing && len == 4 && (std::memcpy(&word, data, 4), word == kHere || word == kStart))
            {
                if (own = outgoing(rdram, word); own.empty())
                    return ret(ctx, 4);
                data = own.data(), len = static_cast<uint32_t>(own.size());
            }
            if (g.relay)
            {
                relayKeepalive();
                if (g.slot >= 0 && addr[4] == 255) // the room, and ourselves like a real LAN's broadcast
                {
                    relayData(0xff, data, len);
                    relayData(g.slot, data, len);
                }
                else if (g.slot >= 0 && addr[5] == 0 && addr[6] == 77 && addr[7] == 10 && addr[4] >= 1 && addr[4] <= 4)
                    relayData(4 - addr[4], data, len);
            }
            else if (addr[4] == 255) // the game's LAN broadcast (x.x.x.255): to each configured peer, and back to ourselves like a real LAN
            {
                for (const in_addr &peer : g.peers)
                    sendOne(data, len, peer, g.port);
                sendOne(data, len, g.me, g.port);
            }
            else
                sendOne(data, len, fromSce(addr), port ? port : g.port);
            ret(ctx, static_cast<int32_t>(len));
        }

        // sceInetRecvFrom(cd, buf, cid, data, len, flags*, addr*, port*, timeout): bytes, or negative with nothing waiting
        void inetRecvFrom(uint8_t *rdram, R5900Context *ctx, Runtime *)
        {
            if (g.sock == kNoSocket)
                return ret(ctx, -0x21e);
            if (g.chosen && !g.playing)
                askForSaves();
            uint8_t own[2048]; // ours can be longer than the game's buffer
            const auto give = [&](int &len) {
                len = std::min(len, int(std::min<uint32_t>(getRegU32(ctx, 8), sizeof own)));
                std::memcpy(at(rdram, getRegU32(ctx, 7)), own, size_t(len));
            };
            if (g.relay)
            {
                relayKeepalive();
                int src = 0;
                int len;
                do
                    len = relayRecv(own, sizeof own, src);
                while (len >= 0 && !incoming(rdram, getRegU32(ctx, 28), own, len, key(virtualIp(src))));
                if (len < 0)
                    return ret(ctx, -1);
                give(len);
                if (const uint32_t out = getRegU32(ctx, 10))
                    toSce(virtualIp(src), at(rdram, out));
                if (const uint32_t out = getRegU32(ctx, 11))
                {
                    const uint32_t p = g.port;
                    std::memcpy(at(rdram, out), &p, 4);
                }
                if (const uint32_t out = getRegU32(ctx, 9))
                    std::memset(at(rdram, out), 0, 4);
                if (g.log)
                    hexdump("recv (relay)", at(rdram, getRegU32(ctx, 7)), static_cast<uint32_t>(len));
                return ret(ctx, len);
            }
            sockaddr_in from{};
            socklen_t fromLen;
            int n;
            do
                fromLen = sizeof from,
                n = static_cast<int>(recvfrom(g.sock, reinterpret_cast<char *>(own), sizeof own, 0, reinterpret_cast<sockaddr *>(&from), &fromLen));
            while (n >= 0 && !incoming(rdram, getRegU32(ctx, 28), own, n, key(from.sin_addr)));
            if (n < 0)
                return ret(ctx, -1);
            give(n);
            if (const uint32_t out = getRegU32(ctx, 10))
                toSce(from.sin_addr, at(rdram, out));
            if (const uint32_t out = getRegU32(ctx, 11))
            {
                const uint32_t p = ntohs(from.sin_port);
                std::memcpy(at(rdram, out), &p, 4);
            }
            if (const uint32_t out = getRegU32(ctx, 9))
                std::memset(at(rdram, out), 0, 4);
            if (g.log)
            {
                std::fprintf(stderr, "[con:net]   from %s:%u ", inet_ntoa(from.sin_addr), ntohs(from.sin_port));
                hexdump("recv", at(rdram, getRegU32(ctx, 7)), static_cast<uint32_t>(n));
            }
            ret(ctx, static_cast<int32_t>(n));
        }

        template <typename T>
        void put(uint8_t *rdram, uint32_t address, T v) { std::memcpy(at(rdram, address), &v, sizeof v); }

        void callGuest(GuestFunction function, uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            R5900Context own = *ctx; // on the thread's own, a pause inside would go on with these registers
            setRegU32(&own, 29, getRegU32(ctx, 29) - kGuestFrame);
            function(rdram, &own, rt);
        }

        // An override that is the game's own function until online play is started.
        template <GuestFunction Ours, GuestFunction Game>
        void whenOn(uint8_t *rdram, R5900Context *ctx, Runtime *rt) { (g.on ? Ours : Game)(rdram, ctx, rt); }

        void setLevel(uint8_t *rdram)
        {
            std::memcpy(at(rdram, kLevelName), g.level.c_str(), g.level.size() + 1);
            put<uint8_t>(rdram, kLevelName + 0x50, 0xff);
            // The start packet makes the game copy 7 bytes from its player-name "vtest2" (not a level on the disc) into
            // levelName: make those bytes the first 7 of the level, which levelName already holds whole.
            std::memset(at(rdram, kStartLevelSource), 0, 7);
            std::memcpy(at(rdram, kStartLevelSource), g.level.c_str(), std::min<size_t>(g.level.size(), 7));
        }

        void netInit(uint8_t *rdram, R5900Context *ctx, Runtime *rt) // before the waiting screen
        {
            setLevel(rdram);
            netInit__Fv_0x131170(rdram, ctx, rt);
        }

        void text(uint8_t *rdram, uint32_t address, const std::string &s) { std::memcpy(at(rdram, address), s.c_str(), s.size() + 1); }

        // The players of a game someone brings a saved character to, on every peer alike: as the game's own online start
        // made them (0x12f214-0x12f558, then gameDeath's MC_LoadRamSlot), and before the level is.
        void makePlayers(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t gp = getRegU32(ctx, 28);
            const auto call = [&](GuestFunction function, uint32_t a0) {
                R5900Context own = *ctx;
                setRegU32(&own, 29, getRegU32(ctx, 29) - kGuestFrame);
                setRegU32(&own, 4, a0);
                runThrough(function, rdram, &own, rt);
            };
            std::vector<const save_image::Bytes *> saves; // by player, null: a new character
            for (const auto &[address, member] : g.known)
                saves.push_back(member.save ? &g.saves[member.save].image : nullptr);
            const uint32_t count = uint32_t(saves.size());
            const save_image::Bytes *world = saves[0] && !save_image::finished(*saves[0]) ? saves[0] : nullptr;
            const auto live = [&](uint32_t slot) { return at(rdram, kPlayers + slot * save_image::kRecord); };

            put<uint32_t>(rdram, gp - kPlayerCount, count);
            put<uint32_t>(rdram, gp - kGameDifficulty, 1u);
            if (saves[0]) // who finished the game goes on to the next difficulty
                put<uint32_t>(rdram, gp - kGameDifficulty, std::clamp<uint32_t>((*saves[0])[save_image::kDifficulty] + !world, 1u, 3u));
            for (uint32_t slot = 0; slot < count; ++slot)
                if (!saves[slot])
                {
                    R5900Context own = *ctx;
                    setRegU32(&own, 29, getRegU32(ctx, 29) - kGuestFrame);
                    race_class::make(rdram, &own, rt, slot);
                }
            if (!world)
            {
                for (uint32_t slot = 0; slot < count; ++slot)
                    if (saves[slot])
                    {
                        std::memcpy(live(slot), save_image::record(*saves[slot], 0), save_image::kRecord);
                        call(&convertIndiciesToPointers__Fi_0x24ffd8, slot);
                        std::memset(live(slot) + save_image::kObject, 0, 4);
                    }
                // A new game: nobody's quests come along, and only the first player's quest items (a finished game's).
                call(&removeAllQuestsFromLog__Fv_0x1c1b50, 0);
                static const save_image::Bytes none = [] {
                    save_image::Bytes r(save_image::kRecord);
                    std::memcpy(r.data() + save_image::kQuest, "None", 5);
                    return r;
                }();
                for (uint32_t slot = 0; slot < count; ++slot)
                {
                    if (saves[slot])
                        std::memcpy(live(slot) + save_image::kQuest, none.data() + save_image::kQuest, save_image::kQuestBytes);
                    if (slot)
                        std::memcpy(live(slot) + save_image::kQuestLog, live(0) + save_image::kQuestLog, save_image::kQuestLogBytes);
                }
                call(&inventorySyncQuestItems__Fi_0x1b1208, 0);
                return;
            }
            // The act first: the game empties its save buffer when that changes, and startNewWorld would do so later.
            text(rdram, kLevelName, save_image::text(world->data(), 20));
            call(&MC_SetActByLevelName__FPc_0x250c10, kLevelName);
            save_image::Bytes image = *world;
            for (uint32_t slot = 1; slot < count; ++slot)
            {
                uint8_t *to = image.data() + save_image::kSlots + slot * save_image::kSlot, *record = to + save_image::kPlace;
                std::memcpy(to, image.data() + save_image::kSlots, save_image::kPlace);
                if (saves[slot])
                    std::memcpy(record, save_image::record(*saves[slot], 0), save_image::kRecord);
                else
                {
                    call(&convertPointersToIndicies__Fi_0x24fcb0, slot);
                    std::memcpy(record, at(rdram, kPacked + slot * save_image::kRecord), save_image::kRecord);
                }
                save_image::share(save_image::record(image, 0), record);
            }
            std::memcpy(image.data() + save_image::kCount, &count, 4);
            std::memcpy(image.data() + save_image::kHeaderCount, &count, 2);
            std::memcpy(at(rdram, save_image::kAddress), image.data(), image.size());
            put<uint32_t>(rdram, gp - kSyncQuestItems, 1u); // the load gives everyone the first player's quest items
            call(&loadRamSlot__Fv_0x2598f8, 0);
        }

        // After the waiting screen, before the level is made: the same random numbers on every peer, whatever each did
        // before (libc rand and the game's own seed both drive level generation).
        void netStart(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const auto seed = [&] {
                bozo::port::libraries(rt).rand.state = 1;
                put<uint32_t>(rdram, getRegU32(ctx, 28) - kRandomSeed, 0u);
            };
            seed();
            if (std::exchange(g.loading, false))
                makePlayers(rdram, ctx, rt), seed();
            netStart__Fv_0x135110(rdram, ctx, rt);
        }

        // "Start Net Game" resets the game just before it makes its players: there it becomes the single-player new game,
        // straight to the selection level (the item copies its level's name, nine bytes, right after).
        void resetGameState(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            if (g.entering && getRegU32(ctx, 31) == kNetItemReset && g.mine.save) // nothing to select: on to the waiting screen
            {
                const uint32_t gp = getRegU32(ctx, 28);
                g.entering = false, g.chosen = true;
                put<uint32_t>(rdram, gp - kNetStarted, 0u);
            }
            else if (g.entering && getRegU32(ctx, 31) == kNetItemReset)
            {
                const uint32_t gp = getRegU32(ctx, 28);
                g.entering = false, g.choosing = true;
                put<uint8_t>(rdram, gp - kNetworkMode, 0);
                put<uint8_t>(rdram, gp - kBroadCastStart, 0);
                put<uint32_t>(rdram, gp - kPlayerCount, 1u);
                race_class::beginAlone(rdram);
                text(rdram, kNetItemLevel, "kelsel2");
                text(rdram, kAfterAccept, g.level);
                text(rdram, kAfterBack, ""); // the title screen
            }
            gameResetGameState__Fv_0x1cd1e0(rdram, ctx, rt);
        }

        void allDone(uint8_t *rdram, R5900Context *ctx, Runtime *rt) // the selection's end: a0 not 0 is Back
        {
            if (g.choosing)
            {
                const uint32_t gp = getRegU32(ctx, 28);
                g.choosing = false;
                text(rdram, kNetItemLevel, "kelethin");
                if (getRegU32(ctx, 4))
                    stop();
                else
                {
                    g.mine.choice = race_class::choice(rdram);
                    g.chosen = true;
                    put<uint8_t>(rdram, gp - kNetworkMode, 1);
                    put<uint8_t>(rdram, gp - kBroadCastStart, 1);
                    put<uint32_t>(rdram, gp - kNetStarted, 0u);
                    put<uint32_t>(rdram, gp - kGameDifficulty, 1u);
                }
            }
            allDone__Fi_0x27dde0(rdram, ctx, rt);
        }

        // The waiting screen lists its peers' addresses: their characters instead, and what it waits for under them.
        void printCentered(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            if (g.chosen && getRegU32(ctx, 31) == kWaitingLine)
            {
                const uint32_t row = getRegU32(ctx, 18) - 1; // s2, already counted on
                uint32_t count;
                std::memcpy(&count, at(rdram, getRegU32(ctx, 28) - kPeerCount), 4);
                if (row < 4)
                    if (const auto who = g.known.find(key(at(rdram, kPeers + row * kPeerSize))); who != g.known.end())
                        text(rdram, getRegU32(ctx, 6), describe(who->second)); // the caller's buffer has 208 bytes
                if (row + 1 == count)
                {
                    const auto centered = [&](float y, const std::u16string &s) {
                        const float wide = overlay::label(rdram, ctx, 3, 0, 0, s, 0);
                        overlay::label(rdram, ctx, 3, 320.0f - wide / 2, y, s, 0x80808080u);
                    };
                    const int without = missing();
                    uint32_t accept;
                    std::memcpy(&accept, at(rdram, kAcceptGlyph), 4);
                    if (g.relay)
                        centered(180, u"Room " + std::u16string(g.cfg.room.begin(), g.cfg.room.end()));
                    if (unlike())
                        centered(230, u"Another player has another version or mods.ini");
                    centered(205, without        ? u"Waiting for " + std::u16string(1, char16_t(u'0' + without)) + u" more to choose a character"
                                  : count > 1 && !shared() ? u"Exchanging characters..."
                                  : !starter()   ? u"Waiting for the host to start"
                                  : count < 2    ? u"Waiting for other players"
                                                 : std::u16string(1, char16_t(accept)) + u"Start");
                }
            }
            fontPrintCentered__FiiPci_0x174420(rdram, ctx, rt);
        }

        // main reads the "--net" argument, which skips the front end; do the same without an argument
        void initChars(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            initChars__FiPPc_0x2cfe98(rdram, ctx, rt);
            put<uint8_t>(rdram, getRegU32(ctx, 28) - kNetworkMode, 1);
        }

        // Started at boot: what the front end's "Start Net Game" item does (0x1c8fac-0x1c9050), then the game loop as usual:
        // it starts the level, runs netInit/netStartNetworkGameInit/netStart (0x2cf364) and the discovery screen.
        void gameLoop(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            if (!g.started)
            {
                g.started = true;
                const uint32_t gp = getRegU32(ctx, 28);
                put<uint8_t>(rdram, gp - kBroadCastStart, 1);
                put<uint8_t>(rdram, gp - kNetworkMode, 1);
                put<uint32_t>(rdram, gp - kGameDifficulty, 1u);
                callGuest(&gameResetGameState__Fv_0x1cd1e0, rdram, ctx, rt);
                for (uint32_t i = 0; i < 4; ++i)
                {
                    R5900Context own = *ctx;
                    setRegU32(&own, 29, getRegU32(ctx, 29) - kGuestFrame);
                    setRegU32(&own, 4, i);
                    setRegU32(&own, 5, 1);
                    setRegU32(&own, 6, kPlayerName);
                    for (int r = 7; r <= 11; ++r)
                        setRegU32(&own, r, 0);
                    playerInit__FiiPcScScScScT2_0x1a1630(rdram, &own, rt);
                }
                setLevel(rdram);
            }
            gameLoop__Fv_0x2cf048(rdram, ctx, rt);
        }

        bool parse(const std::string &text, in_addr &out) { return inet_pton(AF_INET, text.c_str(), &out) == 1; }
    }

    // ---- settings -------------------------------------------------------------------------------------------------

    void setConfigDir(const std::string &dir) { g_configDir = dir; }

    namespace
    {
        std::string configPath()
        {
            if (const char *p = std::getenv("CON_NET_CONFIG"); p && *p)
                return p;
            return g_configDir.empty() ? std::string() : (std::filesystem::path(g_configDir) / "net.ini").string();
        }

        std::string trim(const std::string &t)
        {
            const size_t a = t.find_first_not_of(" \t\r\n"), b = t.find_last_not_of(" \t\r\n");
            return a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
        }

        bool validCode(const std::string &code)
        {
            return code.size() == 6 && code.find_first_not_of("ABCDEFGHJKLMNPQRSTUVWXYZ23456789") == std::string::npos;
        }
    }

    Settings load()
    {
        Settings s;
        std::ifstream in(configPath());
        for (std::string line; std::getline(in, line);)
        {
            const size_t eq = line.find('=');
            if (eq == std::string::npos || line[0] == '#' || line[0] == ';')
                continue;
            const std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
            if (key == "mode")
                s.mode = value;
            else if (key == "room")
                s.room = value;
            else if (key == "relay")
                s.relay = value;
            else if (key == "me")
                s.me = value;
            else if (key == "peers")
                s.peers = value;
            else if (key == "port")
                s.port = static_cast<unsigned>(std::strtoul(value.c_str(), nullptr, 10));
            else if (key == "level" && !value.empty() && value.size() < 0x40)
                s.level = value;
            else if (key == "character")
                s.character = value;
        }
        if (s.mode != "join" && s.mode != "lan")
            s.mode = "host"; // also "off", which the Online page of rc17 and older could write
        return s;
    }

    bool save(const Settings &s)
    {
        const std::string path = configPath();
        if (path.empty())
            return false;
        std::ofstream out(path, std::ios::trunc);
        out << "# Online play, started with Multiplayer on the title screen: mode is lan, host or join.\n"
               "# host opens the room `room` on the relay, join enters it; lan uses me/peers/port.\n"
               "# character is a saved one (save.player, both from 0), or empty for a new one.\n"
            << "mode=" << s.mode << "\nroom=" << s.room << "\nrelay=" << s.relay << "\nme=" << s.me << "\npeers=" << s.peers
            << "\nport=" << s.port << "\nlevel=" << s.level << "\ncharacter=" << s.character << "\n";
        return bool(out);
    }

    std::string newRoomCode()
    {
        static const char alphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"; // no I, O (0, 1 look alike)
        std::random_device rd;
        std::string code;
        for (int i = 0; i < 6; ++i)
            code += alphabet[rd() % 32];
        return code;
    }

    namespace
    {
        // The status line when this process is not the one online: ask the relay about the room (at most every 2 s,
        // never waiting).
        struct Probe
        {
            Socket sock = kNoSocket;
            std::string key, text = "checking the relay...";
            Clock::time_point sent{}, answered{};
        } probe;

        std::string probeRoom(const Settings &s)
        {
            sockaddr_in relay{};
            if (s.relay.empty())
                return kNoRelay;
            if (!validCode(s.room))
                return "enter a 6-character room code";
            if (const Found found = find(s.relay, relay); found != Found::Yes)
                return found == Found::No ? "relay address not found" : "checking the relay...";
            if (probe.sock == kNoSocket)
                probe.sock = udpSocket();
            const std::string key = s.relay + "/" + s.room;
            if (key != probe.key)
                probe.key = key, probe.text = "checking the relay...", probe.sent = {}, probe.answered = {};
            uint8_t d[64];
            while (true)
            {
                const ssize_t n = recv(probe.sock, reinterpret_cast<char *>(d), sizeof d, 0);
                if (n < 1)
                    break;
                if (d[0] == 0x85 && n >= 3)
                {
                    probe.answered = Clock::now();
                    probe.text = !d[1] ? (s.mode == "host" ? "relay reachable, room not open yet" : "no such room: the host has not opened it")
                                       : "room " + s.room + ": " + std::to_string(__builtin_popcount(d[2])) + "/4 players";
                }
            }
            if (Clock::now() - probe.sent > std::chrono::seconds(2))
            {
                uint8_t q[7] = {0x05};
                std::memcpy(q + 1, s.room.c_str(), 6);
                sendto(probe.sock, reinterpret_cast<const char *>(q), sizeof q, 0, reinterpret_cast<sockaddr *>(&relay), sizeof relay);
                probe.sent = Clock::now();
            }
            if (probe.answered == Clock::time_point{} ? Clock::now() - probe.sent > std::chrono::milliseconds(1500) && probe.sent != Clock::time_point{} && probe.text == "checking the relay..."
                                                       : Clock::now() - probe.answered > std::chrono::seconds(5))
                probe.text = "relay unreachable";
            return probe.text;
        }
    }

    std::string status(const Settings &s)
    {
        const bool same = g.on && s.mode == g.cfg.mode && s.room == g.cfg.room && s.relay == g.cfg.relay;
        if (same && !g.error.empty())
            return g.error;
        if (s.mode == "lan")
            return "LAN: this machine " + s.me + ", others " + (s.peers.empty() ? "none set" : s.peers);
        if (!same || g.begun == Clock::time_point{})
            return probeRoom(s);
        if (g.slot < 0)
            return "connecting to the relay...";
        const int n = __builtin_popcount(g.mask);
        if (n > 1 && Clock::now() - g.lastRecv > std::chrono::seconds(5)) // alone, nothing is sent to us
            return "relay unreachable";
        return n < 2 ? "waiting for players " + std::to_string(n) + "/4" : "connected: " + std::to_string(n) + "/4 players";
    }

    void start(const Settings &s)
    {
        hangUp();
        g.on = true;
        g.log = std::getenv("CON_NET_LOG") != nullptr;
        g.cfg = s;
        g.error.clear();
        g.relay = s.mode != "lan";
        g.level = s.level;
        g.port = static_cast<uint16_t>(s.port);
        g.begun = Clock::now();
        g.lastHello = g.lastRecv = {};
        g.me = {};
        g.peers.clear();
        if (!s.character.empty())
        {
            Save save;
            save.image = saves::character(s.character);
            if (save.image.empty())
            {
                fail("that saved character is gone");
                return;
            }
            save.packed = save_image::pack(save.image);
            g.mine.choice = race_class::choiceOf(save_image::record(save.image, 0));
            g.mine.save = std::max(save_image::hash(save.packed), 1u);
            g.mine.size = uint32_t(save.packed.size());
            g.saves[g.mine.save] = std::move(save);
        }
        if (!parse(s.me, g.me))
            std::fprintf(stderr, "[con:net] me is not an IPv4 address\n");
        for (size_t from = 0; from < s.peers.size();)
        {
            const size_t comma = s.peers.find(',', from);
            in_addr ip;
            if (parse(trim(s.peers.substr(from, comma - from)), ip))
                g.peers.push_back(ip);
            from = comma == std::string::npos ? s.peers.size() : comma + 1;
        }
        if (g.relay)
            std::fprintf(stderr, "[con:net] %s room %s on relay %s\n", s.mode.c_str(), s.room.c_str(), s.relay.c_str());
        else
            std::fprintf(stderr, "[con:net] LAN: me %s, %zu peer(s), port %u\n", s.me.c_str(), g.peers.size(), g.port);
    }

    Link link()
    {
        if (!g.error.empty())
            return Link::Failed;
        if (g.relay && g.slot >= 0)
            return Link::Ready;
        if (g.relay && g.cfg.relay.empty())
            return fail(kNoRelay);
        if (g.relay && !validCode(g.cfg.room))
            return fail("enter a 6-character room code");
        if (g.relay)
        {
            if (Clock::now() - g.begun > std::chrono::seconds(6))
                return fail("the relay did not answer");
            const Found found = find(g.cfg.relay, g.relayAddr);
            if (found == Found::No)
                return fail("relay address not found");
            if (found == Found::Pending)
                return Link::Connecting;
        }
        openSocket();
        if (g.sock == kNoSocket)
            return fail(g.relay ? "no network" : "cannot use " + g.cfg.me + " port " + std::to_string(g.port));
        if (!g.relay)
            return Link::Ready;
        if (Clock::now() - g.lastHello > std::chrono::milliseconds(500))
        {
            uint8_t hello[8] = {0x01, static_cast<uint8_t>(g.cfg.mode == "host")};
            std::memcpy(hello + 2, g.cfg.room.c_str(), 6);
            relaySend(hello, sizeof hello);
            g.lastHello = Clock::now();
        }
        int src;
        relayRecv(nullptr, 0, src);
        if (!g.refused.empty())
            return fail(std::string(g.refused));
        return g.slot >= 0 ? Link::Ready : Link::Connecting;
    }

    void stop()
    {
        hangUp();
        g.begun = {};
    }

    void enter() { g.entering = true; }

    void frame() // the room stays ours while a character is made (the relay drops who is silent for 30 s)
    {
        if (!g.choosing || !g.relay || g.sock == kNoSocket)
            return;
        relayKeepalive();
        for (int src; relayRecv(nullptr, 0, src) >= 0;)
            ; // those done already say so again every second
    }

    void install(bozo::port::Registry &runtime)
    {
        runtime.registerFunction(kInetCreate, &whenOn<inetCreate, sceInetCreate_0x2e5348>);
        runtime.registerFunction(kInetClose, &whenOn<inetClose, sceInetClose_0x2e5400>);
        runtime.registerFunction(kInetRecvFrom, &whenOn<inetRecvFrom, sceInetRecvFrom_0x2e5510>);
        runtime.registerFunction(kInetSendTo, &whenOn<inetSendTo, sceInetSendTo_0x2e56d0>);
        runtime.registerFunction(kInetGetInterfaceList, &whenOn<getInterfaceList, sceInetGetInterfaceList_0x2e58a8>);
        runtime.registerFunction(kInetInterfaceControl, &whenOn<interfaceControl, sceInetInterfaceControl_0x2e5930>);
        runtime.registerFunction(kSifSearchModuleByName, &whenOn<searchModule, sceSifSearchModuleByName_0x2dcc68>);
        runtime.registerFunction(0x2e53b8u, &whenOn<inetZero, sceInetOpen_0x2e53b8>);
        runtime.registerFunction(0x2e5d60u, &whenOn<inetZero, sceLibnetInitialize_0x2e5d60>);
        runtime.registerFunction(0x2e5e28u, &whenOn<inetZero, sceLibnetTerminate_0x2e5e28>);
        runtime.registerFunction(0x2e5c58u, &whenOn<inetZero, sceInetCtlDownInterface_0x2e5c58>);
        runtime.registerFunction(0x2e45c0u, &whenOn<inetZero, sceSifMInitRpc_0x2e45c0>);
        runtime.registerFunction(0x2cc4a8u, &whenOn<inetZero, commProcessReal__Fv_0x2cc4a8>); // USB voice chat: its lgAudEnumerate hangs
        runtime.registerFunction(kNetInit, &whenOn<netInit, netInit__Fv_0x131170>);
        runtime.registerFunction(kNetStart, &whenOn<netStart, netStart__Fv_0x135110>);

        runtime.registerFunction(0x1cd1e0u, &whenOn<resetGameState, gameResetGameState__Fv_0x1cd1e0>);
        runtime.registerFunction(0x27dde0u, &whenOn<allDone, allDone__Fi_0x27dde0>);
        runtime.registerFunction(0x174420u, &whenOn<printCentered, fontPrintCentered__FiiPci_0x174420>);

        // Tests: the environment starts online at boot. CON_NET: host/join/lan a mode, anything else but 0 LAN.
        const auto env = [](const char *name) { const char *v = std::getenv(name); return std::string(v ? v : ""); };
        std::string mode = env("CON_NET");
        if (!mode.empty() && mode != "host" && mode != "join")
            mode = mode[0] == '0' ? "" : "lan";
        if (const std::string m = env("CON_NET_MODE"); !m.empty())
            mode = m;
        if (mode != "lan" && mode != "host" && mode != "join")
            return;
        Settings s = load();
        s.mode = mode;
        s.character.clear(); // a new one at boot
        for (const auto &[name, to] : {std::pair{"CON_NET_ROOM", &s.room}, {"CON_NET_RELAY", &s.relay}, {"CON_NET_ME", &s.me},
                                       {"CON_NET_PEERS", &s.peers}, {"CON_NET_LEVEL", &s.level}})
            if (const std::string v = env(name); !v.empty() && v.size() < 0x40)
                *to = v;
        if (const std::string v = env("CON_NET_PORT"); !v.empty())
            s.port = static_cast<unsigned>(std::strtoul(v.c_str(), nullptr, 10));
        for (char &c : s.room)
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (mode == "host" && !validCode(s.room))
            s.room = newRoomCode();
        start(s);
        runtime.registerFunction(kInitChars, &initChars);
        runtime.registerFunction(kGameLoop, &gameLoop);
    }
}
