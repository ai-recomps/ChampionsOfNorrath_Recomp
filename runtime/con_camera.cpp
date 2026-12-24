// The over-the-shoulder camera, in place of doNormalCam while it is on. The game already moves and attacks by the camera's
// yaw (netGetCameraYaw), so the left stick needs nothing here. Angles are the game's: 0x10000 a turn; a player facing where
// the camera looks has the heading 0x4000 - yaw, heading h points along (cos h, sin h); pitch is positive looking down.
#include "con_camera.h"

#include "con_functions.h"
#include "con_mods.h"
#include "con_overlay.h"
#include "con_widescreen.h"
#include "con_world.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <utility>

namespace con::camera
{
    namespace
    {
        constexpr uint32_t kDoNormalCam = 0x0026d4d0u, kSetViewCenter = 0x0017b740u;
        constexpr uint32_t kCastNewStyle = 0x00196c50u, kFindTarget = 0x001a9710u, kProject = 0x00159920u, kStartDialog = 0x001d2578u;

        constexpr uint32_t kCameraPosition = 0x37ee80u, kViewCenter = 0x37ee90u, kCameraObject = 0x484f50u, kCameraMatrix = 0x37ef00u, kViewMatrix = 0x37ef30u;
        constexpr uint32_t kPlayersAt = 0x408600u, kPlayerSize = 0x5db0u, kPlayerObject = 0x5570u, kLocalPlayers = 0x42a3d8u;
        constexpr uint32_t kPads = 0x34beb8u, kPadSize = 0x58u, kPressed = 0x0cu, kRightX = 0x1cu, kRightY = 0x20u;
        constexpr uint32_t kYawReset = 0x200u;
        // Below gp.
        constexpr uint32_t kLocalCount = 0x2aa8u, kAlive = 0x2a60u, kReverseYaw = 0x2a90u, kCutscene = 0x36d8u, kWorld = 0x3550u;
        // Camera fields.
        constexpr uint32_t kTarget = 0x18u, kFocus = 0x24u, kMode = 0x34u, kPad = 0x40u, kLastPad = 0x44u, kInput = 0x60u,
                           kYaw = 0x68u, kPitch = 0x6au, kScripted = 0x16cu;
        // Object fields.
        constexpr uint32_t kPosition = 0x10u, kHeading = 0x38u, kCooldown = 0x49eu, kMount = 0x530u,
                           kFree = 0x578u; // 0 in an attack
        // Player fields.
        constexpr uint32_t kSkill = 0x20u, kWeapon = 0x5c1eu;

        constexpr float kHead = 50.0f, kDistance = 125.0f, kSide = 28.0f, kSkin = 12.0f, kNearest = 14.0f;
        constexpr float kNearPlane = 18.0f, kNearWide = 24.0f, kNearHigh = 9.0f; // the picture's nearest plane, half sizes
        constexpr float kTurn = 560.0f, kTilt = 330.0f; // a frame, the turn as fast as the game's own camera
        constexpr int32_t kLowest = -0x1300, kHighest = 0x2c00, kLevel = 0x500;
        constexpr float kReach = 300.0f, kShotHeight = 36.0f; // the bow's range; about where arrows and spells leave

        constexpr int32_t kLayer = 1;

        std::atomic<bool> g_on{false};
        std::mutex g_lock;
        std::string g_path;

        // Not in save states: it comes back in a frame.
        struct
        {
            bool active = false, crosshair = false, showing = false; // showing: the frame being ended has this camera
            uint32_t object = 0;
            float turn = 0, tilt = 0, pitch = kLevel, distance = kDistance, side = kSide;
            float rise = 0, back = 0;  // speeds: the focus up, the camera back out
            int16_t classic = 0;       // the pitch the game's own camera had
            bool resetting = false;
            int32_t drawing = 0; // frames into an attack
        } g;

        struct Vec
        {
            float x = 0, y = 0, z = 0;
            Vec operator+(Vec o) const { return {x + o.x, y + o.y, z + o.z}; }
            Vec operator-(Vec o) const { return {x - o.x, y - o.y, z - o.z}; }
            Vec operator*(float s) const { return {x * s, y * s, z * s}; }
        };

        template <typename T> T get(const uint8_t *rdram, uint32_t address)
        {
            T value;
            std::memcpy(&value, rdram + (address & 0x1ffffffu), sizeof(T));
            return value;
        }
        template <typename T> void put(uint8_t *rdram, uint32_t address, T value)
        {
            std::memcpy(rdram + (address & 0x1ffffffu), &value, sizeof(T));
        }

        // Guest calls from here run on a context of their own: they run through to their return, never leaving halfway.
        struct Call
        {
            uint8_t *rdram;
            R5900Context own;
            Runtime *rt;
            uint32_t scratch;
            Call(uint8_t *r, const R5900Context *ctx, Runtime *runtime) : rdram(r), own(*ctx), rt(runtime)
            {
                scratch = (getRegU32(ctx, 29) - 0x100u) & ~0xfu;
                setRegU32(&own, 29, scratch - 0x100u);
            }
            void operator()(void (*function)(uint8_t *, R5900Context *, Runtime *)) { function(rdram, &own, rt); }
        };

        void original(uint8_t *rdram, R5900Context *ctx, Runtime *rt) { doNormalCam__6Camera_0x26d4d0(rdram, ctx, rt); }

        uint32_t localObject(const uint8_t *rdram, uint32_t gp)
        {
            if (get<uint32_t>(rdram, gp - kLocalCount) != 1u)
                return 0;
            const uint32_t player = get<uint32_t>(rdram, kLocalPlayers);
            return player < 4u ? get<uint32_t>(rdram, kPlayersAt + player * kPlayerSize + kPlayerObject) : 0u;
        }

        // How much of the way from `from` along `delta` is free of walls.
        float clear(uint8_t *rdram, const R5900Context *ctx, Runtime *rt, Vec from, Vec delta, float radius)
        {
            Call call(rdram, ctx, rt);
            put(rdram, call.scratch, from);
            put(rdram, call.scratch + 0x10u, delta);
            setRegU32(&call.own, 4, get<uint32_t>(rdram, getRegU32(ctx, 28) - kWorld));
            setRegU32(&call.own, 5, call.scratch);
            setRegU32(&call.own, 6, call.scratch + 0x10u);
            setRegU32(&call.own, 7, 0);
            call.own.f[12] = radius;
            call(&worldHitscan__FP12_worldHeaderG6Point3T1fi_0x17b7e0);
            const float hit = call.own.f[0];
            return hit < 0.0f || hit > 1.0f ? 1.0f : hit;
        }

        float clearDrawn(Vec from, Vec delta) { return con::world::clear({from.x, from.y, from.z}, {delta.x, delta.y, delta.z}); }

        void view(uint8_t *rdram, const R5900Context *ctx, Runtime *rt, uint32_t camera, Vec at)
        {
            Call call(rdram, ctx, rt);
            setRegU32(&call.own, 4, camera);
            setRegU32(&call.own, 5, 0);
            call.own.f[12] = at.x;
            call.own.f[13] = at.y;
            call.own.f[14] = at.z;
            call(&BuildMatrix__6CamerafffP6Point3_0x26c190);
        }

        Vec axis(const uint8_t *rdram, uint32_t column) // of the camera: 0 right, 1 down, 2 ahead
        {
            const uint32_t at = kCameraMatrix + column * 4u;
            return {get<float>(rdram, at), get<float>(rdram, at + 0xcu), get<float>(rdram, at + 0x18u)};
        }

        void look(uint8_t *rdram, const R5900Context *ctx, Runtime *rt, uint32_t camera, uint32_t object)
        {
            {
                Call call(rdram, ctx, rt);
                setRegU32(&call.own, 4, camera);
                call(&determineBestController__6Camera_0x26f528);
                put(rdram, camera + kLastPad, get<uint32_t>(rdram, camera + kPad));
                put(rdram, camera + kPad, getRegU32(&call.own, 2));
            }
            const bool input = get<uint32_t>(rdram, camera + kInput) != 0;
            const uint32_t pad = kPads + std::min(get<uint32_t>(rdram, camera + kPad), 3u) * kPadSize;
            float x = input ? stickCurve(get<float>(rdram, pad + kRightX)) : 0.0f;
            const float y = input ? stickCurve(get<float>(rdram, pad + kRightY)) : 0.0f;
            if (get<uint32_t>(rdram, getRegU32(ctx, 28) - kReverseYaw))
                x = -x;
            g.turn += (x * kTurn - g.turn) * 0.35f;
            g.tilt += (y * kTilt - g.tilt) * 0.35f;
            int16_t yaw = get<int16_t>(rdram, camera + kYaw);
            if (input && (get<uint32_t>(rdram, pad + kPressed) & kYawReset))
                g.resetting = true;
            if (x != 0.0f || y != 0.0f)
                g.resetting = false;
            if (g.resetting)
            {
                const int16_t left = int16_t(0x4000 - get<int16_t>(rdram, object + kHeading) - yaw);
                yaw = int16_t(yaw + left / 6);
                g.pitch += (float(kLevel) - g.pitch) / 6.0f;
                g.resetting = std::abs(left) > 0x80;
            }
            yaw = int16_t(yaw + int32_t(std::lround(g.turn)));
            g.pitch = std::clamp(g.pitch + g.tilt, float(kLowest), float(kHighest));
            put(rdram, camera + kYaw, yaw);
        }

        bool holdsBow(const uint8_t *rdram)
        {
            const int8_t weapon = get<int8_t>(rdram, kPlayersAt + get<uint32_t>(rdram, kLocalPlayers) * kPlayerSize + kWeapon);
            return weapon == 4 || weapon == 6;
        }

        int16_t aim(const uint8_t *rdram)
        {
            const Vec from = get<Vec>(rdram, g.object + kPosition), eye = get<Vec>(rdram, kCameraPosition), ahead = axis(rdram, 2);
            return aimHeading({eye.x, eye.y}, {ahead.x, ahead.y}, {from.x, from.y}, g.distance, kReach);
        }

        void turnToAim(uint8_t *rdram, uint32_t object)
        {
            if (g.active && object == g.object)
                put(rdram, object + kHeading, aim(rdram));
        }

        void normalCamera(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t camera = getRegU32(ctx, 4), gp = getRegU32(ctx, 28);
            const uint32_t object = shoulder() ? localObject(rdram, gp) : 0u;
            if (!object || get<uint32_t>(rdram, camera + kMode) != 1u || !get<uint32_t>(rdram, gp - kAlive) ||
                !get<uint32_t>(rdram, gp - kWorld) || get<int8_t>(rdram, gp - kCutscene) ||
                get<int8_t>(rdram, camera + kScripted) || get<uint32_t>(rdram, object + kMount))
            {
                if (std::exchange(g.active, false) && get<int16_t>(rdram, camera + kPitch) == int16_t(std::lround(g.pitch)))
                    put(rdram, camera + kPitch, g.classic);
                return original(rdram, ctx, rt);
            }
            const Vec head = get<Vec>(rdram, object + kPosition) + Vec{0, 0, kHead};
            Vec focus = get<Vec>(rdram, camera + kFocus);
            const auto off = [&] { const Vec d = head - focus; return std::fabs(d.x) + std::fabs(d.y) + std::fabs(d.z); };
            if (!g.active || g.object != object || off() > 200.0f)
            {
                const int16_t classic = g.active ? g.classic : get<int16_t>(rdram, camera + kPitch);
                g = {.active = true, .object = object, .classic = classic};
                focus = head;
                put(rdram, camera + kYaw, int16_t(0x4000 - get<int16_t>(rdram, object + kHeading)));
            }
            const Vec moved = head - focus;
            // Players go up and down in whole units and steps: the height follows by its speed, so no step shows, 30 behind at most.
            g.rise += moved.z * 0.16f - g.rise * 0.8f;
            focus = focus + Vec{moved.x * 0.5f, moved.y * 0.5f, g.rise};
            focus.z = std::clamp(focus.z, head.z - 30.0f, head.z + 30.0f);
            put(rdram, camera + kTarget, head);
            put(rdram, camera + kFocus, focus);
            look(rdram, ctx, rt, camera, object);

            // It stays in the camera: talks start from it, and glide back to it.
            put(rdram, camera + kPitch, int16_t(std::lround(g.pitch)));
            view(rdram, ctx, rt, camera, get<Vec>(rdram, kCameraPosition));
            const Vec right = axis(rdram, 0), down = axis(rdram, 1), ahead = axis(rdram, 2);
            // The room beside a focus, and behind the shoulder there. The drawn walls end the way too, a skin before them:
            // straight back, and to the corners of the near plane.
            const auto beside = [&](Vec from, Vec r) {
                return std::max(std::min(kSide * clear(rdram, ctx, rt, from, r * kSide, kSkin),
                                         (kSide + kSkin) * clearDrawn(from, r * (kSide + kSkin)) - kSkin), 0.0f);
            };
            const auto behind = [&](Vec from, Vec r, Vec d, Vec a) {
                constexpr float kPast = kDistance + kSkin;
                float drawn = clearDrawn(from, a * -kPast);
                for (const float x : {-kNearWide, kNearWide})
                    for (const float y : {-kNearHigh, kNearHigh})
                        drawn = std::min(drawn, clearDrawn(from, r * x + d * y - a * (kPast - kNearPlane)));
                return std::min(kDistance * clear(rdram, ctx, rt, from, a * -kDistance, kSkin), kPast * drawn - kSkin);
            };
            // A wall the player walks or turns into brings the camera in beforehand, a few units a frame, not in one jump.
            constexpr float kInSide = 2.0f, kIn = 7.0f; // a frame
            struct Ahead { float frames; Vec focus, right, down, ahead; };
            std::array<Ahead, 4> soon;
            for (size_t i = 0; i < soon.size(); ++i)
            {
                const float frames = 4.0f * float(i + 1), angle = -g.turn * frames * (3.14159265f / 32768.0f);
                const float c = std::cos(angle), s = std::sin(angle);
                const auto turned = [&](Vec v) { return Vec{v.x * c - v.y * s, v.x * s + v.y * c, v.z}; };
                soon[i] = {frames, focus + Vec{moved.x * 0.5f, moved.y * 0.5f, 0} * frames, turned(right), turned(down), turned(ahead)};
            }
            // Into the room in time, back out slowly.
            const float sideNow = beside(focus, right);
            float side = sideNow;
            for (const Ahead &s : soon)
                side = std::min(side, beside(s.focus, s.right) + s.frames * kInSide * 0.8f);
            g.side = std::min({std::max(side, g.side - kInSide), sideNow, g.side + 1.5f});
            const Vec shoulderAt = focus + right * g.side;
            // Only a wall straight behind brings it in at once; one at a corner of the picture is there for a few frames.
            const float distanceNow = std::min(kDistance * clear(rdram, ctx, rt, shoulderAt, ahead * -kDistance, kSkin),
                                               (kDistance + kSkin) * clearDrawn(shoulderAt, ahead * -(kDistance + kSkin)) - kSkin);
            float distance = behind(shoulderAt, right, down, ahead);
            for (const Ahead &s : soon)
                distance = std::min(distance, behind(s.focus + s.right * g.side, s.right, s.down, s.ahead) + s.frames * kIn * 0.8f);
            distance = std::max(std::min(std::max(distance, g.distance - std::max(kIn, (g.distance - distance) * 0.25f)), distanceNow), kNearest);
            g.back = distance > g.distance ? std::min(g.back + 0.2f, 4.0f) : 0.0f;
            g.distance = std::min(distance, g.distance + g.back);
            view(rdram, ctx, rt, camera, shoulderAt - ahead * g.distance);
            g.crosshair = get<uint32_t>(rdram, camera + kInput) != 0;
            // An archer stays on the aim while shooting, against the left stick; no longer than a shot, for a death or a fall.
            g.drawing = get<int32_t>(rdram, object + kFree) ? 0 : g.drawing + 1;
            if (g.drawing > 0 && g.drawing < 60 && holdsBow(rdram))
                turnToAim(rdram, object);
            ctx->pc = getRegU32(ctx, 31);
        }

        // Not in a cutscene or another of the game's cameras, which can start without a call to doNormalCam.
        bool showing(const uint8_t *rdram, uint32_t gp)
        {
            const uint32_t camera = get<uint32_t>(rdram, kCameraObject);
            return g.active && camera && get<uint32_t>(rdram, camera + kMode) == 1u && !get<int8_t>(rdram, camera + kScripted) &&
                   !get<int8_t>(rdram, gp - kCutscene);
        }

        // What the game calls near the camera (textures to load, effects, sounds) is near a point 600 ahead of it: past
        // the room when the camera stands behind the player.
        void setViewCenter(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            worldSetViewCenter__Fv_0x17b740(rdram, ctx, rt);
            if (showing(rdram, getRegU32(ctx, 28)))
                put(rdram, kViewCenter, get<Vec>(rdram, g.object + kPosition) + axis(rdram, 2) * 200.0f);
        }

        // After the calls whose point goes to the picture in whole pixels of the 640x448 screen, for the next icon or text:
        // the player's, gnomes', Rondo's and NPCs' marks, and the damage numbers.
        constexpr std::array<uint32_t, 6> kMarks = {0x197778u, 0x1d9560u, 0x2014c4u, 0x201eecu, 0x231d34u, 0x232a94u};

        // Numbers, prompts and marks over things in the world are printed where this puts them. The game's camera has
        // nothing behind it; this one does, and those came out mirrored on the picture. They go above it.
        void project(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t out = getRegU32(ctx, 4);
            const bool world = getRegU32(ctx, 5) == kViewMatrix && showing(rdram, getRegU32(ctx, 28));
            const bool mark = std::find(kMarks.begin(), kMarks.end(), getRegU32(ctx, 31)) != kMarks.end();
            matTransform__FP6Point3P8Matrix44T0_0x159920(rdram, ctx, rt);
            if (world && ctx->f[0] < kNearPlane)
            {
                put(rdram, out, Vec{0, -1000, 0});
                ctx->f[0] = 1.0f;
            }
            if (mark)
            {
                const auto rest = [](float v) { return v - std::trunc(v); };
                const Vec at = get<Vec>(rdram, out);
                con::overlay::nudge(rest(at.x / ctx->f[0] * 0.5f), rest(at.y / ctx->f[0]));
            }
        }

        // Some talks (the king's) leave the camera where it is: high above, but here behind the player's back, who hides the
        // other one. They get the glide to the usual view that the other talks have.
        void startDialog(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            if (showing(rdram, getRegU32(ctx, 28)))
                setRegU32(ctx, 6, 1);
            DLG_StartDialog__FPcP9DlgPacketii_0x1d2578(rdram, ctx, rt);
        }

        void castSpell(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            const uint32_t spell = getRegU32(ctx, 5);
            if (spell && aimedSkill(con::mods::original(get<int16_t>(rdram, spell + kSkill))) && get<int16_t>(rdram, getRegU32(ctx, 4) + kCooldown) <= 0)
                turnToAim(rdram, getRegU32(ctx, 4));
            castNewStyle__6PlayerP11spellStruct_0x196c50(rdram, ctx, rt);
        }

        void findTarget(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            if (ctx->f[12] == kReach) // a bow; blades look for theirs closer and strike where the left stick points
                turnToAim(rdram, getRegU32(ctx, 4));
            playerFindTarget__6Playerf_0x1a9710(rdram, ctx, rt);
        }
    }

    bool shoulder() { return g_on.load(std::memory_order_relaxed); }

    void setShoulder(bool on)
    {
        if (g_on.exchange(on) == on)
            return;
        std::lock_guard<std::mutex> lock(g_lock);
        if (!g_path.empty())
            std::ofstream(g_path, std::ios::trunc) << "# The camera, set on the Gameplay page: 0 the game's own, 1 over the shoulder.\n"
                                                   << "shoulder=" << int(on) << "\n";
    }

    void setConfigDir(const std::string &dir)
    {
        std::lock_guard<std::mutex> lock(g_lock);
        g_path = dir.empty() ? "" : (std::filesystem::path(dir) / "camera.ini").string();
        std::ifstream in(g_path);
        for (std::string line; std::getline(in, line);)
            if (line.rfind("shoulder=", 0) == 0)
                g_on.store(line.substr(9, 1) == "1");
    }

    uint64_t closeCover(const std::array<float, 16> &matrix, const std::vector<bozo::render::Vertex> &vertices)
    {
        return g.showing ? cover(matrix, vertices, g.distance * 0.6f, 640.0f * con::widescreen::extent()) : 0u;
    }

    // Where a shot goes: level with the player's hands, so above the middle of the view when looking down.
    void frame(uint8_t *rdram, R5900Context *ctx, Runtime *)
    {
        g.showing = showing(rdram, getRegU32(ctx, 28));
        if (!std::exchange(g.crosshair, false) || !g.active)
            return;
        const float heading = float(aim(rdram)) * (3.14159265f / 32768.0f);
        const Vec at = get<Vec>(rdram, g.object + kPosition) + Vec{std::cos(heading) * kReach, std::sin(heading) * kReach, kShotHeight} -
                       get<Vec>(rdram, kCameraPosition);
        const Vec right = axis(rdram, 0), down = axis(rdram, 1), ahead = axis(rdram, 2);
        const auto dot = [&](Vec a) { return a.x * at.x + a.y * at.y + a.z * at.z; };
        const float depth = std::max(dot(ahead), 1.0f);
        const float x = 320.0f + 320.0f * dot(right) / depth, y = std::clamp(224.0f + 448.0f * dot(down) / depth, 24.0f, 424.0f);
        for (const auto &[grow, colour] : {std::pair{0.0f, 0x80e0f4ffu}, std::pair{1.0f, 0x60000000u}}) { // the 2D list draws the last queued first
            const auto bar = [&](float x0, float y0, float x1, float y1) {
                con::overlay::box(kLayer, x + x0 - grow, y + y0 - grow, x + x1 + grow, y + y1 + grow, colour);
            };
            bar(-12, -0.75f, -5, 0.75f), bar(5, -0.75f, 12, 0.75f), bar(-0.75f, -12, 0.75f, -5), bar(-0.75f, 5, 0.75f, 12);
            bar(-0.75f, -0.75f, 0.75f, 0.75f);
        }
    }

    void install(bozo::port::Registry &runtime)
    {
        if (const char *value = std::getenv("CON_CAMERA"))
            g_on.store(std::strcmp(value, "shoulder") == 0);
        runtime.registerFunction(kDoNormalCam, &normalCamera);
        runtime.registerFunction(kSetViewCenter, &setViewCenter);
        runtime.registerFunction(kCastNewStyle, &castSpell);
        runtime.registerFunction(kFindTarget, &findTarget);
        runtime.registerFunction(kProject, &project);
        runtime.registerFunction(kStartDialog, &startDialog);
    }
}
