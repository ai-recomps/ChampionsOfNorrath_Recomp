#pragma once

#include "bozo/context.h"

namespace con
{
    // The game's function run to its end, for an override with work to do after it. Called on the thread's own context a
    // thread switch can cut it short, at another moment on every machine: online the games then no longer agree.
    // Not for functions that wait for something (BozoEngine's kernel.md, 3b).
    inline void runThrough(void (*function)(uint8_t *, R5900Context *, Runtime *), uint8_t *rdram, R5900Context *ctx, Runtime *rt)
    {
        R5900Context own = *ctx;
        function(rdram, &own, rt);
        setRegU64(ctx, 2, getRegU64(&own, 2));
        ctx->pc = getRegU32(ctx, 31);
    }
}
