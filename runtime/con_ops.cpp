// The PS2's float and VU0 arithmetic for the recompiled code, which is built without optimisation and calls it
// (BOZO_OPS_CALLED, ops_fpu.h): the headers' own functions, optimised here and kept because the table names them.
#include "bozo/recomp.h"

#ifdef BOZO_OPS_CALLED
#error "con_ops.cpp defines what BOZO_OPS_CALLED only declares"
#endif

namespace
{
    template <auto... functions>
    struct Kept
    {
        [[gnu::used]] static void touch()
        {
            using Any = void (*)();
            static volatile Any kept[] = {reinterpret_cast<Any>(functions)...};
            (void)kept[0];
        }
    };
    namespace f = bozo::ps2f;
    namespace v = bozo::vu0;
    template struct Kept<&f::expOf, &f::mantOf, &f::hostBits, &f::toInt, &f::fromInt, &f::hostFloat, &f::isZero, &f::normal, &f::eq,
                         &f::lt, &f::le, &f::add, &f::sub, &f::mul, &f::addNearest, &f::subNearest, &f::div, &f::sqrt, &f::rsqrt,
                         &f::max, &f::min, &f::fromFixed, &f::toFixed, &v::add, &v::sub, &v::mul, &v::madd, &v::msub>;
}
