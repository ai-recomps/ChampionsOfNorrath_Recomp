#include "con_guest_call.h"

#include "con_functions.h"

#include <algorithm>
#include <cstring>
#include <optional>

namespace con::guestcall
{
    namespace
    {
        constexpr uint32_t kFrame = 0x800u, kBlobs = 0x200u, kRamMask = 0x1ffffffu;

        std::optional<Request> g_request;
        std::optional<Result> g_result;
    }

    void request(Request request)
    {
        g_request = std::move(request);
        g_result.reset();
    }

    bool take(Result &result)
    {
        if (!g_result)
            return false;
        result = *g_result;
        g_result.reset();
        return true;
    }

    void frame(uint8_t *rdram, R5900Context *ctx, Runtime *rt)
    {
        if (!g_request)
            return;
        const Request call = std::move(*g_request);
        g_request.reset();
        Result result;
        const BozoFunctionEntry *end = con_function_table + con_function_count;
        const BozoFunctionEntry *entry = std::lower_bound(
            con_function_table, end, call.address, [](const BozoFunctionEntry &e, uint32_t a) { return e.address < a; });
        if (entry != end && entry->address == call.address)
        {
            // On a context of its own the call runs to its end: on the thread's, an event due made it leave halfway.
            R5900Context own = *ctx;
            const uint32_t stack = (getRegU32(&own, 29) - kFrame) & ~0xfu;
            uint32_t at = stack + kBlobs;
            for (size_t i = 0; i < call.integers.size(); ++i)
            {
                uint32_t value = call.integers[i];
                if (!call.blobs[i].empty() && at + call.blobs[i].size() <= stack + kFrame)
                {
                    std::memcpy(rdram + (at & kRamMask), call.blobs[i].data(), call.blobs[i].size());
                    value = at;
                    at = (at + static_cast<uint32_t>(call.blobs[i].size()) + 0xfu) & ~0xfu;
                }
                setRegU64(&own, 4 + static_cast<int>(i), static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(value))));
            }
            for (size_t i = 0; i < call.floats.size(); ++i)
                own.f[12 + i] = call.floats[i];
            setRegU32(&own, 29, stack);
            entry->function(rdram, &own, rt);
            result.found = true;
            result.value = getRegU32(&own, 2);
            result.real = own.f[0];
        }
        g_result = result;
    }
}
