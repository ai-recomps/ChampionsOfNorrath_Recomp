// The game sets its frustum (worldSetFrustum) at worldInit from the aspect at gp - 0x792c and every cutscene frame from
// gp - 0x7838; the aspect only places the side clip planes, the projection does not use it. Widened, the game keeps what
// lies at the sides of the wider picture.
#include "con_widescreen.h"

#include "con_functions.h"

#include "bozo/context.h"

#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>

namespace con::widescreen
{
    namespace
    {
        constexpr uint32_t kWorldSetFrustum = 0x00177810u;
        constexpr uint32_t kWorldAspect = 0x792cu;
        constexpr uint32_t kWorldFov = 0x42480000u, kWorldFar = 0x42a00000u, kWorldNear = 0x3f800000u;
        constexpr uint32_t kGuestFrame = 0x80u;

        std::function<void(float)> g_sink;
        std::atomic<float> g_extent{1.0f};
        std::atomic<int> g_choice{0};
        std::mutex g_lock;
        std::string g_path;
        int g_applied = -1; // the choice the window was told of
        std::array<uint32_t, 4> g_frustum{};
        bool g_frustumWide = false;
        float g_frustumExtent = 0.0f; // the extent it was set with; not in save states: 0 sets it again

        void worldSetFrustum(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            g_frustum = {ctx->fu[12], ctx->fu[13], ctx->fu[14], ctx->fu[15]};
            g_frustumWide = true;
            g_frustumExtent = extent();
            ctx->f[13] *= g_frustumExtent;
            worldSetFrustum__Fffff_0x177810(rdram, ctx, rt);
        }

        void resetWorldFrustum(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
        {
            R5900Context own = *ctx; // on the thread's own, a pause inside would go on with these registers
            for (size_t i = 0; i < g_frustum.size(); ++i)
                own.fu[12 + i] = g_frustum[i];
            setRegU32(&own, 29, getRegU32(ctx, 29) - kGuestFrame);
            worldSetFrustum(rdram, &own, rt);
        }
    }

    void setAspectSink(std::function<void(float)> sink) { g_sink = std::move(sink); }
    float extent() { return g_extent.load(std::memory_order_relaxed); }

    int choice() { return g_choice.load(std::memory_order_relaxed); }

    void setChoice(int index)
    {
        if (index < 0 || index >= int(kAspects.size()) || g_choice.exchange(index) == index)
            return;
        std::lock_guard<std::mutex> lock(g_lock);
        if (!g_path.empty())
            std::ofstream(g_path, std::ios::trunc) << "# The picture's shape, set on the Display page: 16:9, 16:10, 21:9 or 32:9.\n"
                                                   << "aspect=" << kAspects[size_t(index)].name << "\n";
    }

    void setConfigDir(const std::string &dir)
    {
        std::lock_guard<std::mutex> lock(g_lock);
        g_path = dir.empty() ? "" : (std::filesystem::path(dir) / "aspect.ini").string();
        std::ifstream in(g_path);
        for (std::string line; std::getline(in, line);)
            for (size_t i = 0; i < kAspects.size(); ++i)
                if (line == std::string("aspect=") + kAspects[i].name)
                    g_choice.store(int(i));
    }

    void state(bozo::state::Archive &a)
    {
        if (a.loading())
            g_frustumExtent = 0.0f;
        if (a.loading() && !a.sectionLeft())
        {
            g_frustum = {kWorldFov, 0, kWorldFar, kWorldNear};
            g_frustumWide = false;
            return;
        }
        bozo::state::fields(a, g_frustum, g_frustumWide);
    }

    void frame(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
    {
        if (const int now = choice(); now != g_applied) // the port has no 4:3 mode
        {
            g_applied = now;
            const float ratio = kAspects[size_t(now)].ratio;
            g_extent.store(ratio * 3.0f / 4.0f, std::memory_order_relaxed);
            if (g_sink)
                g_sink(ratio);
        }
        if (g_frustum[0] && g_frustumExtent != extent())
        {
            if (!g_frustum[1])
                std::memcpy(&g_frustum[1], rdram + ((getRegU32(ctx, 28) - kWorldAspect) & 0x1ffffffu), 4);
            resetWorldFrustum(rdram, ctx, rt);
        }
    }

    void install(bozo::port::Registry &runtime)
    {
        runtime.registerFunction(kWorldSetFrustum, &worldSetFrustum);
    }
}
