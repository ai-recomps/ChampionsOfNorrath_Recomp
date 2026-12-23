#include "bozo/context.h"
#include "bozo/port.h"
#include "bozo/runtime.h"

#include <cstdio>
#include <cstring>
#include <xmmintrin.h>

namespace con::vu0
{
    void install(bozo::port::Registry &runtime);
}

int main()
{
    bozo::port::Registry registry;
    con::vu0::install(registry);
    Runtime rt;
    R5900Context ctx;
    for (const auto &entry : registry.vu0Programs())
        if (entry.address == 0x10)
            entry.function(rt.memory.ram(), &ctx, &rt);

    for (const auto &entry : registry.vu0Programs())
    {
        if (entry.address != 0x20)
            continue;
        ctx.vu0_vf[5].f[2] = 0.1f;
        ctx.vu0_vf[5].f[3] = 0.9949874f;
        const unsigned saved = _mm_getcsr();
        _MM_SET_ROUNDING_MODE(_MM_ROUND_NEAREST);
        entry.function(rt.memory.ram(), &ctx, &rt);
        const unsigned rounding = _MM_GET_ROUNDING_MODE();
        _mm_setcsr(saved);

        uint32_t xx;
        std::memcpy(&xx, rt.memory.vu0Data() + 3 * 16, sizeof(xx));
        if (xx == 0x3f7ae147u && rounding == _MM_ROUND_NEAREST)
            return 0;
        std::fprintf(stderr, "bone matrix xx = %08x, caller rounding mode = %x\n", xx, rounding);
        return 1;
    }
    std::fprintf(stderr, "bone matrix program missing\n");
    return 1;
}
